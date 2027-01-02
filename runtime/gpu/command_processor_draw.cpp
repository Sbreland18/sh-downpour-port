// Draw execution of the command processor: guest draws and resolves translated to RHI calls
// (Phase 2, milestone 2). Register and fetch constant layouts follow Xenia (registers.h,
// xenos.h: PA_*, RB_*, SQ_*, xe_gpu_vertex_fetch_t, xe_gpu_texture_fetch_t) and are checked
// against the title's own draws (docs/phase2-render.md, "Frame structure").
//
// eDRAM model (docs/phase2-render.md, "Logical render target"): the title renders 1280x720
// with predicated tiling, i.e. the same commands once per eDRAM tile with a window offset.
// The host keeps one logical render target and ignores the window offset (the logical
// coordinates are the same for every tile), and a resolve copies its logical rectangle into
// the host texture that stands for the destination guest texture. Its pixels are those of
// the scene's surface (pitch 880, 2xMSAA); clears drawn through another view of the same
// eDRAM (pitch 440, 4xMSAA) are mapped into them (SurfaceViewScale).

#include "command_processor.h"
#include "guest_memory.h"
#include "object_motion_shader.h"
#include "log.h"
#include "menu_mouse.h"
#include "photo_mode.h"
#include "port_config.h"
#include "vfs.h"

#include <bit>
#include <chrono>
#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <future>
#include <iterator>
#include <numeric>
#include <optional>
#include <utility>

#define XXH_INLINE_ALL
#include <xxhash.h>

#include <SDL3/SDL_cpuinfo.h>

uint64_t GuestHashAvx2(const uint8_t* data, size_t bytes); // fast_hash_avx2.cpp

#ifdef _WIN32
// kernel32 (DrawMarkersWanted); declared here rather than through windows.h, whose ERROR macro
// would clash with LOG_GPU(ERROR, ...).
extern "C" __declspec(dllimport) void* __stdcall GetModuleHandleW(const wchar_t* name);
#endif

namespace
{
    constexpr uint32_t PM4_DRAW_INDX = 0x22;
    // The title's own screen, which its registers speak of, and the host's targets for it
    // (AspectRatio and RenderResolution in graphics.ini; fixed before the title starts).
    constexpr uint32_t kTitleWidth = Port::Config::kTitleWidth, kTitleHeight = Port::Config::kTitleHeight;
    uint32_t RenderWidth() { return Port::Config::Get().render_width; }
    uint32_t RenderHeight() { return Port::Config::Get().render_height; }

    namespace Reg
    {
        constexpr uint32_t RB_SURFACE_INFO = 0x2000, RB_COLOR_INFO = 0x2001, RB_DEPTH_INFO = 0x2002;
        constexpr uint32_t PA_SC_WINDOW_OFFSET = 0x2080, PA_SC_WINDOW_SCISSOR_TL = 0x2081, PA_SC_WINDOW_SCISSOR_BR = 0x2082;
        constexpr uint32_t VGT_MAX_VTX_INDX = 0x2100, VGT_MIN_VTX_INDX = 0x2101, VGT_INDX_OFFSET = 0x2102;
        constexpr uint32_t RB_COLOR_MASK = 0x2104;
        constexpr uint32_t RB_STENCILREFMASK_BF = 0x210C, RB_STENCILREFMASK = 0x210D, RB_ALPHA_REF = 0x210E;
        constexpr uint32_t PA_CL_VPORT_XSCALE = 0x210F; // XSCALE, XOFFSET, YSCALE, YOFFSET, ZSCALE, ZOFFSET
        constexpr uint32_t RB_DEPTHCONTROL = 0x2200, RB_BLENDCONTROL0 = 0x2201, RB_COLORCONTROL = 0x2202;
        constexpr uint32_t PA_CL_CLIP_CNTL = 0x2204;
        constexpr uint32_t PA_SU_SC_MODE_CNTL = 0x2205, PA_CL_VTE_CNTL = 0x2206, RB_MODECONTROL = 0x2208;
        constexpr uint32_t PA_SU_VTX_CNTL = 0x2302;
        constexpr uint32_t PA_SU_POLY_OFFSET_FRONT_SCALE = 0x2380, PA_SU_POLY_OFFSET_FRONT_OFFSET = 0x2381; // BACK_SCALE, BACK_OFFSET
        constexpr uint32_t RB_COPY_CONTROL = 0x2318, RB_COPY_DEST_BASE = 0x2319, RB_COPY_DEST_PITCH = 0x231A,
                           RB_COPY_DEST_INFO = 0x231B;
        constexpr uint32_t RB_DEPTH_CLEAR = 0x231D, RB_COLOR_CLEAR = 0x231E;
        constexpr uint32_t ALU_CONSTANTS_VS = 0x4000, ALU_CONSTANTS_PS = 0x4400; // 256 float4 each
        constexpr uint32_t FETCH_CONSTANTS = 0x4800;
    }

    uint32_t R(uint32_t index) { return Video::ReadRegister(index); }

    float RegFloat(uint32_t index)
    {
        const uint32_t v = R(index);
        float f;
        memcpy(&f, &v, sizeof(f));
        return f;
    }

    // Sign-extended 15-bit field (PA_SC_WINDOW_OFFSET).
    int32_t Signed15(uint32_t v) { return int32_t(v << 17) >> 17; }

    // Port::SetPillarboxedPicture: for a draw whose fetch constant 0 is a texture of the set
    // size (dword 2: width - 1 in bits 0-12, height - 1 in bits 13-25) and whose viewport covers
    // the whole width x height logical target, of another aspect, the factors that shrink it to
    // the picture's aspect, centred: x below 1 on a wider target (pillarbox), y below 1 on a
    // taller one (letterbox, 16:10). {1, 1} for any other draw.
    struct PictureFit
    {
        float x = 1.0f, y = 1.0f;
        bool Fitted() const { return x < 1.0f || y < 1.0f; }
    };

    // is_picture: set when the draw is the picture, whatever the target's aspect (a movie or a menu
    // backdrop: frame generation pauses on such a frame, SetFrameGenerationInputs).
    PictureFit PillarboxedDraw(float width, float height, const float scale[2], const float offset[2], bool& is_picture)
    {
        unsigned w = 0, h = 0;
        Port::PillarboxedPicture(w, h);
        if (w == 0 || h == 0)
            return {};
        if (std::fabs(2.0f * scale[0] - width) >= 1.0f || std::fabs(2.0f * offset[0] - width) >= 1.0f ||
            std::fabs(-2.0f * scale[1] - height) >= 1.0f || std::fabs(2.0f * offset[1] - height) >= 1.0f)
            return {};
        const uint32_t texture = Reg::FETCH_CONSTANTS;
        if ((R(texture) & 3) != 2) // fetch constant type 2 = texture
            return {};
        const uint32_t size = R(texture + 2);
        if ((size & 0x1FFF) + 1 != w || ((size >> 13) & 0x1FFF) + 1 != h)
            return {};
        is_picture = true;
        if (std::fabs(width * float(h) - height * float(w)) <= float(w))
            return {}; // the target has the picture's aspect
        const float target = width / height, picture = float(w) / float(h);
        return target > picture ? PictureFit{picture / target, 1.0f} : PictureFit{1.0f, target / picture};
    }

    // Fetch constants 0 to 2 hold a video picture's planes: brightness, and two of half its size for
    // the colour, one byte a pixel each (this title's movies, drawn by the XDK's WMV player).
    bool VideoPlanesBound()
    {
        uint32_t size[3];
        for (uint32_t i = 0; i < 3; i++)
        {
            const uint32_t fetch = Reg::FETCH_CONSTANTS + 6 * i;
            if ((R(fetch) & 3) != 2 || (R(fetch + 1) & 0x3F) != 2) // a texture, format 2 = k_8
                return false;
            size[i] = R(fetch + 2);
        }
        const uint32_t w = (size[0] & 0x1FFF) + 1, h = ((size[0] >> 13) & 0x1FFF) + 1;
        return size[1] == size[2] && (size[1] & 0x1FFF) + 1 == (w + 1) / 2 && ((size[1] >> 13) & 0x1FFF) + 1 == (h + 1) / 2;
    }

    // What keeps a picture made for the title's 16:9 screen in shape on a width x height one, centred.
    PictureFit TitleScreenFit(float width, float height)
    {
        const float k = width * float(Port::Config::kTitleHeight) / (height * float(Port::Config::kTitleWidth));
        if (std::fabs(k - 1.0f) < 0.002f)
            return {};
        return k > 1.0f ? PictureFit{1.0f / k, 1.0f} : PictureFit{1.0f, k};
    }

    // Downpour draws its HUD and menus into a 1024x720 picture and lays that over the scene with one
    // full-screen quad (VS 19086831E4AF6FAA, PS F6B806012F8B5822, the picture in fetch constant 0): the only
    // picture of that size it draws from.
    bool HudPictureBound()
    {
        const uint32_t fetch = Reg::FETCH_CONSTANTS;
        return (R(fetch) & 3) == 2 && (R(fetch + 2) & 0x3FFFFFF) == ((720u - 1) << 13 | (1024u - 1));
    }

    // Its opening credits: each a 1024x256 picture (fetch constant 1) laid over the scene through a 2D
    // material (PS BD12650C6E9856BA).
    bool CreditPictureBound()
    {
        const uint32_t fetch = Reg::FETCH_CONSTANTS + 6;
        return (R(fetch) & 3) == 2 && (R(fetch + 2) & 0x3FFFFFF) == ((256u - 1) << 13 | (1024u - 1));
    }

    // XXH3 of guest bytes, with AVX2 where the CPU has it (the same value either way).
    uint64_t GuestHash(const uint8_t* data, size_t bytes)
    {
        static const bool avx2 = SDL_HasAVX2();
        return avx2 && bytes > 240 ? GuestHashAvx2(data, bytes) : XXH3_64bits(data, bytes); // up to 240 bytes XXH3 is scalar
    }

    // GPU endian swap (xenos.h Endian: 0 none, 1 8in16, 2 8in32, 3 16in32) as the XOR that
    // takes a byte address within a 32-bit unit to the address of the byte that ends up there
    // in the little-endian value the GPU sees.
    uint32_t EndianXor(uint32_t endian)
    {
        switch (endian & 3)
        {
        case 1: return 1;
        case 2: return 3;
        case 3: return 2;
        default: return 0;
        }
    }

    // Host pointer to `size` bytes of guest physical memory, or nullptr if the range is not
    // inside one allocation.
    const uint8_t* PhysicalRange(uint32_t phys, uint32_t size)
    {
        phys &= 0x1FFFFFFF;
        if (size == 0 || phys + uint64_t(size) > GuestMemory::kPhysicalSize)
            return nullptr;
        const uint32_t guest = GuestMemory::PhysicalToGuest(phys);
        if (guest == 0 || GuestMemory::PhysicalToGuest(phys + size - 1) != guest + size - 1)
            return nullptr;
        return GuestMemory::GuestToHost<const uint8_t>(guest);
    }

    // Copy guest bytes with an endian swap. `phys` must be aligned to 4.
    void CopySwapped(uint8_t* dst, const uint8_t* src, uint32_t size, uint32_t endian)
    {
        // Whole words first (vectorised by the compiler: this runs for every changed vertex chunk),
        // then the bytes left over.
        const uint32_t words = size / 4;
        const auto each_word = [&](auto swap) {
            for (uint32_t i = 0; i < words; i++)
            {
                uint32_t v;
                memcpy(&v, src + 4 * size_t(i), 4);
                v = swap(v);
                memcpy(dst + 4 * size_t(i), &v, 4);
            }
        };
        switch (endian & 3)
        {
        case 1: each_word([](uint32_t v) { return ((v & 0x00FF00FFu) << 8) | ((v >> 8) & 0x00FF00FFu); }); break;
        case 2: each_word([](uint32_t v) { return (v << 24) | ((v & 0xFF00u) << 8) | ((v >> 8) & 0xFF00u) | (v >> 24); }); break;
        case 3: each_word([](uint32_t v) { return (v << 16) | (v >> 16); }); break;
        default: memcpy(dst, src, size_t(words) * 4); break;
        }
        const uint32_t x = EndianXor(endian);
        for (uint32_t i = words * 4; i < size; i++)
            dst[i] = src[i ^ x];
    }

    // Xenia texture_address.h Tiled2D (BSD-3-Clause): byte offset of block (x, y) in a tiled
    // 2D surface with a 32-aligned pitch in blocks. Valid for negative offsets too.
    int32_t Tiled2D(int32_t x, int32_t y, uint32_t pitch_aligned, uint32_t bytes_per_block_log2)
    {
        const int32_t outer_blocks = ((y >> 5) * int32_t(pitch_aligned >> 5) + (x >> 5)) << 6;
        const int32_t inner_blocks = (((y >> 1) & 7) << 3) | (x & 7);
        const int32_t outer_inner_bytes = (outer_blocks | inner_blocks) << bytes_per_block_log2;
        const uint32_t bank = (y >> 4) & 1;
        const uint32_t pipe = ((x >> 3) & 3) ^ (((y >> 3) & 1) << 1);
        return int32_t(((y & 1) << 4) | (pipe << 6) | (bank << 11)) | (outer_inner_bytes & 15) |
               (((outer_inner_bytes >> 4) & 1) << 5) | (((outer_inner_bytes >> 5) & 7) << 8) | (outer_inner_bytes >> 8 << 12);
    }

    // Xenos vertex format (xenos.h VertexFormat) to an input-layout format; Unknown if not
    // supported yet. Components are in the low bits of the swapped 32-bit word (Xenia's vfetch
    // decoding), which is the host format's little-endian order.
    Rhi::Format VertexFormat(const MicrocodeVertexFetch& f)
    {
        switch (f.format)
        {
        case 6: // k_8_8_8_8
            if (f.isInteger)
                return Rhi::Format::Unknown; // unnormalised integer: needs a float conversion in the shader
            return f.isSigned ? Rhi::Format::R8G8B8A8_SNORM : Rhi::Format::R8G8B8A8_UNORM;
        case 36: return Rhi::Format::R32_FLOAT;
        case 37: return Rhi::Format::R32G32_FLOAT;
        case 38: return Rhi::Format::R32G32B32A32_FLOAT;
        case 57: return Rhi::Format::R32G32B32_FLOAT;
        default: return Rhi::Format::Unknown;
        }
    }

    bool IsFloatFormat(Rhi::Format f)
    {
        return f == Rhi::Format::R32_FLOAT || f == Rhi::Format::R32G32_FLOAT || f == Rhi::Format::R32G32B32_FLOAT ||
               f == Rhi::Format::R32G32B32A32_FLOAT;
    }

    // RB_BLENDCONTROL factor (xenos.h BlendFactor). `constant`: set when a constant factor
    // is used (the RHI pipeline has no blend constant yet).
    Rhi::BlendFactor BlendFactor(uint32_t v, bool& constant)
    {
        using F = Rhi::BlendFactor;
        switch (v)
        {
        case 0: return F::Zero;
        case 1: return F::One;
        case 4: return F::SrcColor;
        case 5: return F::InvSrcColor;
        case 6: return F::SrcAlpha;
        case 7: return F::InvSrcAlpha;
        case 8: return F::DestColor;
        case 9: return F::InvDestColor;
        case 10: return F::DestAlpha;
        case 11: return F::InvDestAlpha;
        case 12: case 14: constant = true; return F::Constant;
        case 13: case 15: constant = true; return F::InvConstant;
        case 16: return F::SrcAlphaSaturate;
        default: constant = true; return F::One;
        }
    }

    Rhi::BlendOp BlendOp(uint32_t v)
    {
        switch (v)
        {
        case 1: return Rhi::BlendOp::Subtract;
        case 2: return Rhi::BlendOp::Min;
        case 3: return Rhi::BlendOp::Max;
        case 4: return Rhi::BlendOp::RevSubtract;
        default: return Rhi::BlendOp::Add;
        }
    }

    Rhi::AddressMode AddressMode(uint32_t clamp)
    {
        switch (clamp)
        {
        case 0: return Rhi::AddressMode::Wrap;
        case 1: return Rhi::AddressMode::Mirror;
        case 6: return Rhi::AddressMode::Border;
        default: return Rhi::AddressMode::Clamp; // mirror-clamp and halfway modes: closest available
        }
    }

    template <typename T>
    void Append(std::string& key, const T& value)
    {
        key.append(reinterpret_cast<const char*>(&value), sizeof(value));
    }

    // Per-draw debug markers are recorded while a graphics capture or profiling tool is in the
    // process (PIX's GPU capturer, RenderDoc, Nsight Graphics): checked once, at the first draw.
    bool DrawMarkersWanted()
    {
#ifdef _WIN32
        static const bool wanted = GetModuleHandleW(L"WinPixGpuCapturer.dll") != nullptr ||
                                   GetModuleHandleW(L"renderdoc.dll") != nullptr ||
                                   GetModuleHandleW(L"Nvda.Graphics.Interception.dll") != nullptr ||
                                   [] {
                                       char* v = nullptr; // the GPU marker log (d3d12_device.cpp)
                                       size_t length = 0;
                                       const bool on = _dupenv_s(&v, &length, "DOWNPOUR_GPU_MARKER_LOG") == 0 && v != nullptr && v[0] == '1';
                                       free(v);
                                       return on;
                                   }();
        return wanted;
#else
        return false;
#endif
    }
}

size_t CommandProcessor::KeyBytesHash::operator()(const std::string& key) const
{
    return size_t(XXH3_64bits(key.data(), key.size()));
}

void CommandProcessor::LogOnce(const char* format, ...)
{
    char buf[512];
    va_list args;
    va_start(args, format);
    vsnprintf(buf, sizeof(buf), format, args);
    va_end(args);
    if (m_logged_once.insert(buf).second)
        LOG_GPU(WARN, "%s (logged once)", buf);
}

void CommandProcessor::ExecuteDraw(uint32_t opcode, const uint32_t* data, uint32_t count, uint32_t initiator,
                                   const CompiledShader& vs, const CompiledShader& ps)
{
    // RB_MODECONTROL.edram_mode (xenos.h ModeControl): 4 color + depth, 5 depth only, 6 copy.
    const uint32_t mode = R(Reg::RB_MODECONTROL) & 7;
    if (mode != 6)
        m_last_draw_surface = R(Reg::RB_SURFACE_INFO);
    switch (mode)
    {
    case 4: // colour + depth
    case 5: // depth only (colour writes masked in RenderDraw)
        if (vs.ok && ps.ok)
            RenderDraw(opcode, data, count, initiator, vs, ps);
        break;
    case 6:
        if (vs.ok)
            Resolve(vs);
        break;
    default:
        LogOnce("Draws in eDRAM mode %u are not rendered yet", mode);
        break;
    }
}

bool CommandProcessor::ReadVertexBuffer(uint32_t fetch_constant, std::vector<uint8_t>& out, uint64_t begin, uint64_t end)
{
    const uint32_t d0 = R(Reg::FETCH_CONSTANTS + 2 * fetch_constant), d1 = R(Reg::FETCH_CONSTANTS + 2 * fetch_constant + 1);
    if ((d0 & 3) != 3) // xenos.h FetchConstantType::kVertex
    {
        LogOnce("Vertex fetch constant %u is not a vertex fetch constant (%08X %08X)", fetch_constant, d0, d1);
        return false;
    }
    const uint32_t phys = d0 & ~3u, size = ((d1 >> 2) & 0xFFFFFF) * 4;
    const uint8_t* src = PhysicalRange(phys, size);
    if (src == nullptr)
    {
        LogOnce("Vertex fetch constant %u: buffer 0x%08X (%u bytes) is not in allocated physical memory", fetch_constant, phys,
                size);
        return false;
    }
    begin = std::min<uint64_t>(begin, size);
    end = std::clamp<uint64_t>(end, begin, size);
    out.resize(size_t(end - begin));
    CopySwapped(out.data(), src + begin, uint32_t(end - begin), d1 & 3);
    return true;
}

uint64_t CommandProcessor::SampledHash(const uint8_t* data, size_t bytes, size_t runs)
{
    constexpr size_t kMaxRuns = 64, kRun = 64;
    runs = std::clamp<size_t>(runs, 2, kMaxRuns);
    if (bytes <= runs * kRun)
        return GuestHash(data, bytes);
    uint8_t sample[kMaxRuns * kRun];
    for (size_t i = 0; i < runs; i++)
        memcpy(sample + i * kRun, data + i * (bytes - kRun) / (runs - 1), kRun);
    return GuestHash(sample, runs * kRun);
}

// Guest buffer cache: a GPU copy of guest bytes (endian-swapped or converted), kept in chunks.
// A draw checks the chunks it reads (first..last) against the hash of the guest bytes each was
// uploaded from, and re-uploads the changed ones (consecutive ones in one copy). A chunk is
// checked once per frame (a sampled hash, the full hash every kFullCheckFrames frames) until
// it is seen to change, then fully on every use: the title rewrites
// dynamic vertex rings between draws of one frame (the post-process passes draw from a 512 KB
// ring), while its meshes share large static buffers.
template <typename Source, typename Build>
bool CommandProcessor::RefreshGuestChunks(GuestBuffer& e, uint32_t buffer_size, uint32_t chunks, uint32_t first, uint32_t last,
                                          const char* name, const Source& source, const Build& build)
{
    if (e.buffer == nullptr || e.buffer->Size() != buffer_size)
    {
        const auto t0 = std::chrono::steady_clock::now();
        e.buffer = m_device->CreatePooledBuffer(buffer_size, name);
        m_work_frame.buffer_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        m_work_frame.buffers++;
        e.chunks.assign(chunks, {});
        if (e.buffer == nullptr)
            return false;
    }
    last = std::min(last, chunks - 1);
    std::vector<uint8_t>& run = m_chunk_run;
    std::vector<uint8_t>& bytes = m_chunk_bytes;
    run.clear();
    uint32_t run_offset = 0;
    auto flush = [&] {
        if (!run.empty())
            m_device->UploadBuffer(*e.buffer, run_offset, run.data(), uint32_t(run.size()));
        run.clear();
    };
    // A draw that reads one or two small chunks (screen-space quads and rects) always hashes
    // them in full: titles rewrite such vertices between draws of one frame in a place whose
    // first contents each frame are the same, so the chunk never looked dynamic and later draws
    // reused the first draw's vertices (BlitzWare's band clears and movie composites). A chunk
    // that stayed the same through kSteadyFrames frames of that is a mesh, and is checked as
    // any other: small meshes were 27 MB of hashing a frame in this title's opening cutscene.
    const bool small_draw = last - std::min(first, last) < 2;
    for (uint32_t c = first; c <= last; c++)
    {
        GuestBuffer::Chunk& k = e.chunks[c];
        const ChunkSource src = source(c);
        const bool always = small_draw && src.bytes <= 4096 && k.steady < kSteadyFrames;
        if (k.uploaded && !k.dynamic && k.checked_frame == m_frames && !always)
        {
            flush();
            continue;
        }
        const bool first_use = k.checked_frame != m_frames;
        k.checked_frame = m_frames;
        // A chunk never seen to change: sampled hash each frame, full hash every
        // kFullCheckFrames frames (as guest textures).
        const uint64_t sampled = always ? 0 : SampledHash(src.data, src.bytes, 4);
        if (k.uploaded && !k.dynamic && !always && sampled == k.sampled && m_check_clock < k.full_frame + kFullCheckFrames)
        {
            flush();
            continue;
        }
        const uint64_t hash = GuestHash(src.data, src.bytes);
        if (!k.uploaded)
        {
            const uint64_t spread = c % kFullCheckFrames;
            k.full_frame = m_check_clock >= spread ? m_check_clock - spread : 0;
        }
        else
            k.full_frame = m_check_clock;
        if (k.uploaded && hash == k.hash)
        {
            if (!always)
                k.sampled = sampled;
            else if (first_use && !k.dynamic)
                k.steady++;
            flush();
            continue;
        }
        k.sampled = always ? SampledHash(src.data, src.bytes, 4) : sampled;
        k.dynamic |= k.uploaded;
        k.uploaded = true;
        k.steady = 0;
        k.hash = hash;
        bytes.clear();
        build(c, bytes);
        if (run.empty())
            run_offset = src.dst_offset;
        run.insert(run.end(), bytes.begin(), bytes.end());
        m_frame.buffer_uploads++;
    }
    flush();
    return true;
}

// The surface's vertex shader, VS 91FE39D430D420CE: position (input 0) times the rows c6-c9 is the place in the
// world, times c0-c3 the clip position; input 3 holds the texture coordinates. A point of the surface is a sum of
// its corners, a + b + c = 1, in clip space as in the picture, so the inverse of the corners' clip (x, y, w)
// takes a place on the screen to (a, b, c) up to a factor.
void CommandProcessor::NoteMenuSurface(const std::vector<MicrocodeVertexFetch>& fetches, const uint32_t (&vs_constants)[1024],
                                       const float ndc_scale[4], const float ndc_offset[4])
{
    const auto c = [&](uint32_t row, uint32_t i) { return std::bit_cast<float>(vs_constants[4 * row + i]); };
    float m[3][3] = {}, uv[3][2] = {}; // a column / row for each of three corners
    uint32_t found = 0;
    for (const MicrocodeVertexFetch& f : fetches)
    {
        if (f.usageIndex != 0 && f.usageIndex != 3)
            continue;
        const uint32_t d0 = R(Reg::FETCH_CONSTANTS + 2 * f.fetchConstant), d1 = R(Reg::FETCH_CONSTANTS + 2 * f.fetchConstant + 1);
        const uint32_t size = ((d1 >> 2) & 0xFFFFFF) * 4;
        const uint8_t* src = (d0 & 3) == 3 && size >= (2 * f.stride + f.offset) * 4 + VertexElementBytes(f.format) ? PhysicalRange((d0 & ~3u) & 0x1FFFFFFF, size) : nullptr;
        if (src == nullptr)
            return;
        for (uint32_t v = 0; v < 3; v++)
        {
            float in[4];
            if (!ConvertVertexElement(f, src + size_t(v * f.stride + f.offset) * 4, d1 & 3, in))
                return;
            if (f.usageIndex == 3)
            {
                uv[v][0] = in[1], uv[v][1] = in[0]; // read as .yx
                continue;
            }
            float world[4], clip[4];
            for (uint32_t i = 0; i < 4; i++)
                world[i] = in[0] * c(6, i) + in[1] * c(7, i) + in[2] * c(8, i) + c(9, i);
            for (uint32_t i = 0; i < 4; i++)
                clip[i] = world[0] * c(0, i) + world[1] * c(1, i) + world[2] * c(2, i) + world[3] * c(3, i);
            m[0][v] = clip[0] * ndc_scale[0] + clip[3] * ndc_offset[0];
            m[1][v] = clip[1] * ndc_scale[1] + clip[3] * ndc_offset[1];
            m[2][v] = clip[3];
        }
        found |= f.usageIndex == 0 ? 1 : 2;
    }
    if (found != 3)
        return;
    float adjugate[3][3];
    for (uint32_t i = 0; i < 3; i++)
        for (uint32_t j = 0; j < 3; j++)
        {
            const uint32_t a = (j + 1) % 3, b = (j + 2) % 3, d = (i + 1) % 3, e = (i + 2) % 3;
            adjugate[i][j] = m[a][d] * m[b][e] - m[a][e] * m[b][d];
        }
    // (Not divided by the determinant: a common factor falls out of a homography, but its sign has to be
    // right for a point in front of the camera.)
    const float determinant = m[0][0] * adjugate[0][0] + m[0][1] * adjugate[1][0] + m[0][2] * adjugate[2][0];
    if (determinant == 0)
        return;
    Port::MenuMouse::Surface to_picture{};
    for (uint32_t j = 0; j < 3; j++)
        for (uint32_t i = 0; i < 3; i++)
        {
            to_picture[j] += uv[i][0] * adjugate[i][j] / determinant;
            to_picture[3 + j] += uv[i][1] * adjugate[i][j] / determinant;
            to_picture[6 + j] += adjugate[i][j] / determinant;
        }
    Port::MenuMouse::SetSurface(to_picture);
}

// Components of one vertex element converted to float4 (formats the input layout cannot
// read directly). Components are in the low bits first, as in VertexFormat().
bool CommandProcessor::ConvertVertexElement(const MicrocodeVertexFetch& f, const uint8_t* src, uint32_t endian, float out[4])
{
    const uint32_t x_or = EndianXor(endian);
    auto word = [&](uint32_t i) {
        uint32_t v = 0;
        for (uint32_t b = 0; b < 4; b++)
            v |= uint32_t(src[(4 * i + b) ^ x_or]) << (8 * b);
        return v;
    };
    auto field = [&](uint32_t v, uint32_t shift, uint32_t bits) {
        const uint32_t raw = (v >> shift) & ((1u << bits) - 1);
        if (f.isSigned)
        {
            const int32_t s = int32_t(raw << (32 - bits)) >> (32 - bits);
            if (f.isInteger)
                return float(s);
            return std::max(float(s) / float((1u << (bits - 1)) - 1), -1.0f);
        }
        return f.isInteger ? float(raw) : float(raw) / float((1u << bits) - 1);
    };
    auto half = [](uint32_t h) {
        const uint32_t sign = (h >> 15) & 1, e = (h >> 10) & 0x1F, m = h & 0x3FF;
        float v = e == 0 ? std::ldexp(float(m), -24) : std::ldexp(1.0f + float(m) / 1024.0f, int(e) - 15);
        return sign ? -v : v;
    };
    out[0] = out[1] = out[2] = 0.0f;
    out[3] = 1.0f;
    switch (f.format)
    {
    case 6: // k_8_8_8_8 (integer)
        for (uint32_t c = 0; c < 4; c++)
            out[c] = field(word(0), 8 * c, 8);
        break;
    case 7: // k_2_10_10_10
        out[0] = field(word(0), 0, 10), out[1] = field(word(0), 10, 10), out[2] = field(word(0), 20, 10);
        out[3] = field(word(0), 30, 2);
        break;
    case 16: // k_10_11_11: x 11 bits, y 11 bits, z 10 bits (Xenia dxbc_shader_translator_fetch.cc)
        out[0] = field(word(0), 0, 11), out[1] = field(word(0), 11, 11), out[2] = field(word(0), 22, 10);
        break;
    case 17: // k_11_11_10: x 10 bits, y 11 bits, z 11 bits
        out[0] = field(word(0), 0, 10), out[1] = field(word(0), 10, 11), out[2] = field(word(0), 21, 11);
        break;
    case 25: // k_16_16
        out[0] = field(word(0), 0, 16), out[1] = field(word(0), 16, 16);
        break;
    case 26: // k_16_16_16_16
        out[0] = field(word(0), 0, 16), out[1] = field(word(0), 16, 16), out[2] = field(word(1), 0, 16), out[3] = field(word(1), 16, 16);
        break;
    case 31: // k_16_16_FLOAT
        out[0] = half(word(0) & 0xFFFF), out[1] = half(word(0) >> 16);
        break;
    case 32: // k_16_16_16_16_FLOAT
        out[0] = half(word(0) & 0xFFFF), out[1] = half(word(0) >> 16), out[2] = half(word(1) & 0xFFFF), out[3] = half(word(1) >> 16);
        break;
    case 36: case 37: case 57: case 38: // k_32_FLOAT, k_32_32_FLOAT, k_32_32_32_FLOAT, k_32_32_32_32_FLOAT
        for (uint32_t c = 0; c < VertexElementBytes(f.format) / 4; c++)
        {
            const uint32_t v = word(c);
            memcpy(&out[c], &v, 4);
        }
        break;
    default:
        return false;
    }
    if (f.expAdjust != 0)
        for (uint32_t c = 0; c < 4; c++)
            out[c] = std::ldexp(out[c], f.expAdjust);
    return true;
}

uint32_t CommandProcessor::VertexElementBytes(uint32_t format)
{
    switch (format)
    {
    case 6: case 7: case 16: case 17: case 25: case 31: case 36: return 4;
    case 26: case 32: case 37: return 8;
    case 57: return 12;
    case 38: return 16;
    default: return 0;
    }
}

// VGT_INDX_OFFSET (24 bits) is added to every vertex index, auto-generated or fetched, before
// the vertex fetch; the result is then clamped to [VGT_MIN_VTX_INDX, VGT_MAX_VTX_INDX] (Xenia's
// vertex_index_offset / vertex_index_min / vertex_index_max system constants). The title's
// full-screen post-process triangle is auto-indexed with an offset of 0x18A1 into a shared
// vertex pool. The clamp is not applied, so a draw that would need it is logged.
uint32_t CommandProcessor::IndexOffset(uint32_t min_index, uint32_t max_index)
{
    using namespace Reg;
    const uint32_t offset = R(VGT_INDX_OFFSET) & 0xFFFFFF;
    const uint32_t lo = R(VGT_MIN_VTX_INDX) & 0xFFFFFF, hi = R(VGT_MAX_VTX_INDX) & 0xFFFFFF;
    if (min_index + offset < lo || max_index + offset > hi)
        LogOnce("Vertex indices %u-%u + offset %u fall outside VGT_MIN/MAX_VTX_INDX %u-%u (clamp not emulated)", min_index,
                max_index, offset, lo, hi);
    return offset;
}

// Every vertex the guest buffer has room for, converted to float4, in a texture 4096 texels wide
// (xenosFetchVertex); converted again when the guest's bytes change.
bool CommandProcessor::PullVertices(const CompiledShader& vs, Geometry& g)
{
    constexpr uint32_t kWidth = 4096;
    for (const auto& f : vs.translation.vertex_fetches)
    {
        const uint32_t d0 = R(Reg::FETCH_CONSTANTS + 2 * f.fetchConstant), d1 = R(Reg::FETCH_CONSTANTS + 2 * f.fetchConstant + 1);
        const uint32_t phys = (d0 & ~3u) & 0x1FFFFFFF, size = ((d1 >> 2) & 0xFFFFFF) * 4, endian = d1 & 3;
        const uint32_t stride = f.stride * 4, offset = f.offset * 4, element_bytes = VertexElementBytes(f.format);
        const uint8_t* src = (d0 & 3) == 3 ? PhysicalRange(phys, size) : nullptr;
        if (src == nullptr || element_bytes == 0 || offset + element_bytes > size)
        {
            LogOnce("Vertex fetch %u by computed index (VS %016llX, constant %u: %08X %08X, format %u) cannot be read", f.usageIndex,
                    static_cast<unsigned long long>(m_vs), f.fetchConstant, d0, d1, f.format);
            return false;
        }
        const uint32_t capacity = stride == 0 ? 1 : (size - offset - element_bytes) / stride + 1;
        const uint32_t key = f.format | (f.isSigned ? 0x100 : 0) | (f.isInteger ? 0x200 : 0) | (uint32_t(f.expAdjust & 0x3F) << 10);
        GuestBuffer& e = m_guest_buffers[{3, phys, size, endian | (key << 2), stride | (offset << 16)}];
        e.used_frame = m_frames;
        const uint64_t hash = XXH3_64bits(src, size);
        if (e.texture == nullptr || e.texture_hash != hash)
        {
            Rhi::TextureDesc td;
            td.width = std::min(capacity, kWidth);
            td.height = (capacity + kWidth - 1) / kWidth;
            td.format = Rhi::Format::R32G32B32A32_FLOAT;
            td.name = "vertex elements read by index";
            if (e.texture == nullptr)
                e.texture = m_device->CreateTexture(td);
            if (e.texture == nullptr)
                return false; // logged by the device
            std::vector<float> texels(size_t(td.width) * td.height * 4);
            for (uint32_t v = 0; v < capacity; v++)
                if (!ConvertVertexElement(f, src + size_t(v) * stride + offset, endian, &texels[size_t(v) * 4]))
                {
                    LogOnce("Vertex format %u could not be converted", f.format);
                    return false;
                }
            m_device->UploadTexture(*e.texture, texels.data(), td.width * 16);
            e.texture_hash = hash;
        }
        g.pull[f.usageIndex] = m_device->TextureIndex(*e.texture, Rhi::Swizzle{});
    }
    return true;
}

// Geometry drawn from cached GPU buffers: point/line/triangle lists and strips.
bool CommandProcessor::GpuGeometry(uint32_t opcode, const uint32_t* data, uint32_t count, uint32_t initiator,
                                   const CompiledShader& vs, Geometry& g)
{
    const uint32_t prim = initiator & 0x3F, source = (initiator >> 6) & 3, index_count = initiator >> 16;
    g.gpu = true;
    g.count = index_count;
    switch (prim)
    {
    case 0x01: g.desc.topology = Rhi::Topology::PointList; break;
    case 0x02: g.desc.topology = Rhi::Topology::LineList; break;
    case 0x03: g.desc.topology = Rhi::Topology::LineStrip; break;
    case 0x04: g.desc.topology = Rhi::Topology::TriangleList; break;
    case 0x06: g.desc.topology = Rhi::Topology::TriangleStrip; break;
    case 0x12: // quad patches (Xenia, xenos.h kQuadPatch), one index each
        if (source != 2 || !vs.translation.vertex_fetches.empty())
        {
            LogOnce("Quad patches with an index buffer or vertex data (VS %016llX) are not supported yet", static_cast<unsigned long long>(m_vs));
            return false;
        }
        break;
    default:
        LogOnce("Primitive type %u is not supported yet", prim);
        return false;
    }

    // Indices: auto-generated (0..n-1) or a cached DMA index buffer.
    uint32_t min_index = 0, max_index = index_count - 1;
    if (source == 0 && opcode == PM4_DRAW_INDX && count >= 4)
    {
        const bool index32 = ((initiator >> 11) & 1) != 0;
        const uint32_t phys = data[2] & 0x1FFFFFFF, endian = data[3] >> 30, bytes = index_count * (index32 ? 4 : 2);
        // The endian swap works on 32-bit units of memory: read from the unit that holds the
        // first index (16-bit index buffers are only 2-byte aligned).
        const uint32_t lead = phys & 3, span = (lead + bytes + 3) & ~3u;
        const uint8_t* src = PhysicalRange(phys - lead, span);
        if (src == nullptr)
        {
            LogOnce("Index buffer 0x%08X (%u bytes) is not in allocated physical memory", phys, bytes);
            return false;
        }
        // One chunk, keyed by the exact bytes a draw reads: small ones are checked in full on every use,
        // larger ones as vertex buffers are (once a frame until seen to change).
        GuestBuffer& e = m_guest_buffers[{0, phys, index_count, (index32 ? 4u : 0u) | endian, 0}]; e.used_frame = m_frames;
        if (!RefreshGuestChunks(e, bytes, 1, 0, 0, "guest index buffer", [&](uint32_t) { return ChunkSource{src, span, 0}; },
                                [&](uint32_t, std::vector<uint8_t>& out) {
                                    std::vector<uint8_t> swapped(span);
                                    CopySwapped(swapped.data(), src, span, endian);
                                    out.assign(swapped.begin() + lead, swapped.begin() + lead + bytes);
                                    e.min_index = ~0u, e.max_index = 0;
                                    for (uint32_t i = 0; i < index_count; i++)
                                    {
                                        uint32_t v = 0;
                                        memcpy(&v, out.data() + i * (index32 ? 4 : 2), index32 ? 4 : 2);
                                        e.min_index = std::min(e.min_index, v), e.max_index = std::max(e.max_index, v);
                                    }
                                }))
            return false;
        min_index = e.min_index;
        max_index = e.max_index;
        g.gpu_index = e.buffer.get();
        g.gpu_index32 = index32;
        g.indexed = true;
    }
    else if (source != 2)
    {
        LogOnce("Draw packet %02X with index source %u is not supported yet", opcode, source);
        return false;
    }
    g.base_vertex = IndexOffset(min_index, max_index);
    if (vs.translation.reads_index)
    {
        g.index_offset = g.base_vertex;
        g.base_vertex = 0;
        if (prim == 0x12)
        {
            // Tessellation (Xenia, register_table.inc): VGT_HOS_CNTL's mode (0 discrete, 1
            // continuous, 2 adaptive) and VGT_HOS_MAX_TESS_LEVEL, a float one below the segments
            // along an edge. Every patch gets the same whole number of them.
            const uint32_t level_bits = R(0x2286);
            float level = 0;
            memcpy(&level, &level_bits, 4);
            if (Tracing())
                LOG_GPU(INFO, "  patches: output path %u, mode %u, levels %08X to %08X", R(0x2284), R(0x2285), R(0x2287), level_bits);
            if (R(0x2285) == 2)
                LogOnce("Adaptive tessellation is drawn at its highest level");
            g.patch_segments = uint32_t(std::clamp(std::ceil(level + 1.0f), 1.0f, 16.0f));
            g.count = index_count * g.patch_segments * g.patch_segments * 6;
            g.desc.topology = Rhi::Topology::TriangleList;
        }
        return !vs.translation.pulls_vertices || PullVertices(vs, g);
    }
    min_index += g.base_vertex, max_index += g.base_vertex;

    // Vertex streams: one cached buffer per fetch constant for formats the input layout reads,
    // and one converted float4 stream per element for the others.
    struct Source
    {
        uint32_t fetch_constant, phys, size, endian;
        uint32_t begin, end; // bytes this draw reads (direct formats)
        const uint8_t* src;
    };
    static thread_local std::vector<Source> sources; // kept for its memory
    sources.clear();
    auto source_for = [&](uint32_t fc) -> Source* {
        for (auto& s : sources)
            if (s.fetch_constant == fc)
                return &s;
        const uint32_t d0 = R(Reg::FETCH_CONSTANTS + 2 * fc), d1 = R(Reg::FETCH_CONSTANTS + 2 * fc + 1);
        if ((d0 & 3) != 3) // xenos.h FetchConstantType::kVertex
        {
            LogOnce("Vertex fetch constant %u is not a vertex fetch constant (%08X %08X)", fc, d0, d1);
            return nullptr;
        }
        const uint32_t phys = (d0 & ~3u) & 0x1FFFFFFF, size = ((d1 >> 2) & 0xFFFFFF) * 4;
        const uint8_t* src = PhysicalRange(phys, size);
        if (src == nullptr)
        {
            LogOnce("Vertex fetch constant %u: buffer 0x%08X (%u bytes) is not in allocated physical memory", fc, phys, size);
            return nullptr;
        }
        sources.push_back({fc, phys, size, d1 & 3, ~0u, 0, src});
        return &sources.back();
    };
    // First pass: check every element and find how much of each buffer the draw reads.
    for (const auto& f : vs.translation.vertex_fetches)
    {
        Source* s = source_for(f.fetchConstant);
        if (s == nullptr)
            return false;
        const uint32_t stride = f.stride * 4, offset = f.offset * 4, element_bytes = VertexElementBytes(f.format);
        if (element_bytes == 0)
        {
            LogOnce("Vertex format %u%s%s (VS %016llX) is not supported yet", f.format, f.isSigned ? " signed" : "",
                    f.isInteger ? " integer" : "", static_cast<unsigned long long>(m_vs));
            return false;
        }
        const uint64_t end = uint64_t(max_index) * stride + offset + element_bytes;
        // The last vertices' element may reach past the end for components the shader leaves out
        // (converted below, with zeros there); it has to start inside.
        if (uint64_t(max_index) * stride + offset >= s->size)
        {
            LogOnce("Draw reads past vertex buffer %u (index %u, stride %u, %u bytes)", s->fetch_constant, max_index, stride, s->size);
            return false;
        }
        if (end <= s->size && f.expAdjust == 0 && VertexFormat(f) != Rhi::Format::Unknown)
        {
            s->begin = std::min(s->begin, uint32_t(std::min<uint64_t>(uint64_t(min_index) * stride + offset, s->size)));
            s->end = std::max(s->end, std::min(uint32_t((end + 3) & ~3ull), s->size));
        }
    }
    for (const auto& f : vs.translation.vertex_fetches)
    {
        Source* s = source_for(f.fetchConstant);
        const uint32_t stride = f.stride * 4, offset = f.offset * 4, element_bytes = VertexElementBytes(f.format);
        const bool past_end = uint64_t(max_index) * stride + offset + element_bytes > s->size;
        const Rhi::Format direct = f.expAdjust == 0 && !past_end ? VertexFormat(f) : Rhi::Format::Unknown;
        if (direct != Rhi::Format::Unknown)
        {
            GuestBuffer& e = m_guest_buffers[{1, s->phys, s->size, s->endian, 0}]; e.used_frame = m_frames;
            constexpr uint32_t kChunk = 4096;
            const uint32_t chunks = (s->size + kChunk - 1) / kChunk;
            auto chunk_source = [&](uint32_t c) {
                const uint32_t at = c * kChunk;
                return ChunkSource{s->src + at, std::min(kChunk, s->size - at), at};
            };
            if (!RefreshGuestChunks(e, s->size, chunks, s->begin / kChunk, (s->end - 1) / kChunk, "guest vertex buffer", chunk_source,
                                    [&](uint32_t c, std::vector<uint8_t>& out) {
                                        const ChunkSource cs = chunk_source(c);
                                        out.resize(cs.bytes);
                                        CopySwapped(out.data(), cs.data, cs.bytes, s->endian);
                                    }))
                return false;
            // one slot per (buffer, stride)
            uint32_t slot = 0;
            for (; slot < g.gpu_streams.size(); slot++)
                if (g.gpu_streams[slot].buffer == e.buffer.get() && g.gpu_streams[slot].stride == stride)
                    break;
            if (slot == g.gpu_streams.size())
                g.gpu_streams.push_back({e.buffer.get(), stride});
            g.desc.elements.push_back({f.usageIndex, direct, slot, offset});
            continue;
        }
        // Converted stream: float4 per vertex for every vertex the guest buffer has room for,
        // in chunks of 256 vertices.
        constexpr uint32_t kChunkVertices = 256;
        const uint32_t capacity = stride == 0 ? 1 : (s->size - offset - (past_end ? 1 : element_bytes)) / stride + 1;
        const uint32_t chunks = (capacity + kChunkVertices - 1) / kChunkVertices;
        const uint32_t key = f.format | (f.isSigned ? 0x100 : 0) | (f.isInteger ? 0x200 : 0) | (uint32_t(f.expAdjust & 0x3F) << 10) | (past_end ? 0x10000 : 0);
        GuestBuffer& e = m_guest_buffers[{2, s->phys, s->size, s->endian | (key << 2), stride | (offset << 16)}]; e.used_frame = m_frames;
        auto chunk_source = [&](uint32_t c) {
            const uint32_t v0 = c * kChunkVertices, v1 = std::min(v0 + kChunkVertices, capacity);
            const uint32_t at = v0 * stride + offset, end = std::min((v1 - 1) * stride + offset + element_bytes, s->size);
            return ChunkSource{s->src + at, end - at, v0 * 16};
        };
        bool converted = true;
        if (!RefreshGuestChunks(e, capacity * 16, chunks, min_index / kChunkVertices, max_index / kChunkVertices,
                                "converted vertex stream", chunk_source, [&](uint32_t c, std::vector<uint8_t>& out) {
                                    const uint32_t v0 = c * kChunkVertices, v1 = std::min(v0 + kChunkVertices, capacity);
                                    out.resize(size_t(v1 - v0) * 16);
                                    for (uint32_t v = v0; v < v1; v++)
                                    {
                                        float value[4];
                                        const uint32_t first = v * stride + offset;
                                        const uint8_t* element = s->src + first;
                                        uint8_t padded[16] = {};
                                        if (first + element_bytes > s->size)
                                        {
                                            memcpy(padded, element, s->size - first);
                                            element = padded;
                                        }
                                        converted &= ConvertVertexElement(f, element, s->endian, value);
                                        memcpy(out.data() + size_t(v - v0) * 16, value, 16);
                                    }
                                }))
            return false;
        if (!converted)
        {
            LogOnce("Vertex format %u could not be converted", f.format);
            return false;
        }
        g.desc.elements.push_back({f.usageIndex, Rhi::Format::R32G32B32A32_FLOAT, uint32_t(g.gpu_streams.size()), 0});
        g.gpu_streams.push_back({e.buffer.get(), 16});
    }
    return true;
}

// Geometry rebuilt on the CPU: vertex data read and expanded per draw.
bool CommandProcessor::CpuGeometry(uint32_t opcode, const uint32_t* data, uint32_t count, uint32_t initiator,
                                   const CompiledShader& vs, Geometry& g)
{
    const uint32_t prim = initiator & 0x3F, source = (initiator >> 6) & 3, index_count = initiator >> 16;
    // Indices (VGT_DRAW_INITIATOR source: 0 DMA, 2 auto-generated).
    std::vector<uint32_t> indices(index_count);
    if (source == 2)
        std::iota(indices.begin(), indices.end(), 0u);
    else if (source == 0 && opcode == PM4_DRAW_INDX && count >= 4)
    {
        const bool index32 = ((initiator >> 11) & 1) != 0;
        const uint32_t phys = data[2], endian = data[3] >> 30, bytes = index_count * (index32 ? 4 : 2);
        // The endian swap works on 32-bit units of memory, so read from the unit that holds
        // the first index (16-bit index buffers are only 2-byte aligned).
        const uint32_t lead = phys & 3, span = (lead + bytes + 3) & ~3u;
        const uint8_t* src = PhysicalRange(phys - lead, span);
        if (src == nullptr)
        {
            LogOnce("Index buffer 0x%08X (%u bytes) is not in allocated physical memory", phys, bytes);
            return false;
        }
        std::vector<uint8_t> swapped(span);
        CopySwapped(swapped.data(), src, span, endian);
        const uint8_t* first = swapped.data() + lead;
        for (uint32_t i = 0; i < index_count; i++)
        {
            if (index32)
                memcpy(&indices[i], first + 4 * i, 4);
            else
            {
                uint16_t v;
                memcpy(&v, first + 2 * i, 2);
                indices[i] = v;
            }
        }
    }
    else
    {
        LogOnce("Draw packet %02X with index source %u is not supported yet", opcode, source);
        return false;
    }
    // Only the vertices from the first to the last the indices reach are read (first_vertex on; the
    // indices are made relative to it): quads come from large shared buffers, a few vertices a draw.
    uint32_t index_offset = 0, first_vertex = 0, vertex_count = 0;
    if (!indices.empty())
    {
        const auto [lo_it, hi_it] = std::minmax_element(indices.begin(), indices.end());
        const uint32_t lo = *lo_it, hi = *hi_it;
        index_offset = IndexOffset(lo, hi);
        first_vertex = lo + index_offset;
        vertex_count = hi - lo + 1;
        for (uint32_t& i : indices)
            i -= lo;
    }

    // Vertex streams: one per vertex fetch constant the shader reads.
    struct Stream
    {
        uint32_t fetch_constant = 0, stride = 0;
        std::vector<uint8_t> data;
    };
    std::vector<Stream> streams;
    Rhi::PipelineDesc& desc = g.desc;
    for (const auto& f : vs.translation.vertex_fetches)
    {
        const Rhi::Format format = f.expAdjust == 0 ? VertexFormat(f) : Rhi::Format::Unknown;
        if (format == Rhi::Format::Unknown)
        {
            // Converted on the CPU to a float4 stream of its own, as GpuGeometry's converted
            // streams (Sneak King's alpha-blended quad lists fetch k_8_8_8_8 signed integer).
            const uint32_t element_bytes = VertexElementBytes(f.format);
            const uint32_t d0 = R(Reg::FETCH_CONSTANTS + 2 * f.fetchConstant), d1 = R(Reg::FETCH_CONSTANTS + 2 * f.fetchConstant + 1);
            const uint32_t phys = (d0 & ~3u) & 0x1FFFFFFF, size = ((d1 >> 2) & 0xFFFFFF) * 4;
            const uint32_t stride = f.stride * 4, offset = f.offset * 4;
            const uint8_t* src = (d0 & 3) == 3 ? PhysicalRange(phys, size) : nullptr;
            if (element_bytes == 0 || src == nullptr || uint64_t(offset) + element_bytes > size)
            {
                LogOnce("Vertex format %u%s%s (VS %016llX) is not supported yet", f.format, f.isSigned ? " signed" : "",
                        f.isInteger ? " integer" : "", static_cast<unsigned long long>(m_vs));
                return false;
            }
            Stream converted;
            converted.fetch_constant = ~0u; // never shared with a raw stream
            converted.stride = stride == 0 ? 0 : 16;
            const uint32_t all = stride == 0 ? 1 : (size - offset - element_bytes) / stride + 1;
            const uint32_t from = stride == 0 ? 0 : std::min(first_vertex, all), capacity = stride == 0 ? 1 : std::min(vertex_count, all - from);
            converted.data.resize(size_t(capacity) * 16);
            for (uint32_t v = 0; v < capacity; v++)
            {
                float value[4];
                if (!ConvertVertexElement(f, src + size_t(from + v) * stride + offset, d1 & 3, value))
                {
                    LogOnce("Vertex format %u could not be converted", f.format);
                    return false;
                }
                memcpy(converted.data.data() + size_t(v) * 16, value, 16);
            }
            desc.elements.push_back({f.usageIndex, Rhi::Format::R32G32B32A32_FLOAT, uint32_t(streams.size()), 0});
            streams.push_back(std::move(converted));
            continue;
        }
        auto it = std::find_if(streams.begin(), streams.end(), [&](const Stream& s) { return s.fetch_constant == f.fetchConstant; });
        if (it == streams.end())
        {
            Stream s;
            s.fetch_constant = f.fetchConstant;
            s.stride = f.stride * 4;
            // (An element may start beyond its vertex: offsets are 8 bits of dwords, elements up to 16 bytes.)
            const uint64_t begin = uint64_t(first_vertex) * s.stride;
            if (!ReadVertexBuffer(f.fetchConstant, s.data, begin, begin + uint64_t(vertex_count) * s.stride + 255 * 4 + 16))
                return false;
            streams.push_back(std::move(s));
            it = streams.end() - 1;
        }
        desc.elements.push_back({f.usageIndex, format, uint32_t(it - streams.begin()), f.offset * 4});
    }

    // Every vertex the indices reach must be inside its buffer.
    const uint32_t max_index = *std::max_element(indices.begin(), indices.end());
    for (const auto& e : desc.elements)
    {
        Stream& s = streams[e.slot];
        // The last vertex starts inside the buffer and an element hangs over its end: read as zeros.
        // This title draws its depth-of-field blur with a vertex shader that fetches nine texture
        // coordinates from a buffer that holds one, and uses the first.
        const uint64_t need = uint64_t(max_index) * s.stride + e.offset + Rhi::FormatBytes(e.format);
        if (need > s.data.size() && uint64_t(max_index) * s.stride < s.data.size() && need - s.data.size() <= 256)
            s.data.resize(size_t(need));
        if (uint64_t(max_index) * s.stride + e.offset + Rhi::FormatBytes(e.format) > s.data.size())
        {
            LogOnce("Draw reads past vertex buffer %u (index %u, stride %u, %zu bytes)", s.fetch_constant, max_index, s.stride,
                    s.data.size());
            return false;
        }
    }

    // Primitive type (xenos.h PrimitiveType) to a host topology.
    bool indexed = source != 2 || index_offset != 0;
    switch (prim)
    {
    case 0x01: desc.topology = Rhi::Topology::PointList; break;
    case 0x02: desc.topology = Rhi::Topology::LineList; break;
    case 0x03: desc.topology = Rhi::Topology::LineStrip; break;
    case 0x04: desc.topology = Rhi::Topology::TriangleList; break;
    case 0x06: desc.topology = Rhi::Topology::TriangleStrip; break;
    case 0x05: // fan -> list
    {
        std::vector<uint32_t> list;
        for (uint32_t i = 1; i + 1 < indices.size(); i++)
            list.insert(list.end(), {indices[0], indices[i], indices[i + 1]});
        indices = std::move(list);
        indexed = true;
        break;
    }
    case 0x0D: // quad list -> list
    {
        std::vector<uint32_t> list;
        for (uint32_t i = 0; i + 3 < indices.size(); i += 4)
            list.insert(list.end(), {indices[i], indices[i + 1], indices[i + 2], indices[i], indices[i + 2], indices[i + 3]});
        indices = std::move(list);
        indexed = true;
        break;
    }
    case 0x08: // rectangle list: three corners per rectangle, the fourth derived (below)
        break;
    default:
        LogOnce("Primitive type %u is not supported yet", prim);
        return false;
    }
    if (indices.empty())
        return false; // VERIFIED_NOOP: fewer vertices than one primitive draws nothing.

    // Rectangle lists: each rectangle becomes two triangles. The diagonal is the longest edge
    // of the triangle given by the first vertex element (the position the clear and resolve
    // shaders pass through); the fourth corner of every float attribute is a + b - corner.
    if (prim == 0x08)
    {
        const Rhi::VertexElement* position = nullptr;
        for (const auto& e : desc.elements)
            if (e.semantic_index == 0)
                position = &e;
        if (position == nullptr || !IsFloatFormat(position->format) || Rhi::FormatBytes(position->format) < 8)
        {
            LogOnce("Rectangle list without a float position in its first vertex element (VS %016llX)",
                    static_cast<unsigned long long>(m_vs));
            return false;
        }
        const uint32_t rects = uint32_t(indices.size() / 3);
        std::vector<std::vector<uint8_t>> expanded(streams.size());
        for (uint32_t r = 0; r < rects; r++)
        {
            const uint32_t* v = &indices[3 * r];
            auto xy = [&](uint32_t vertex, float out[2]) {
                const Stream& s = streams[position->slot];
                memcpy(out, s.data.data() + size_t(vertex) * s.stride + position->offset, 8);
            };
            float p[3][2];
            for (int i = 0; i < 3; i++)
                xy(v[i], p[i]);
            auto dist = [&](int a, int b) {
                const float dx = p[a][0] - p[b][0], dy = p[a][1] - p[b][1];
                return dx * dx + dy * dy;
            };
            // corner k is the vertex opposite the longest edge (i, j)
            int k = 2;
            if (dist(1, 2) >= dist(0, 1) && dist(1, 2) >= dist(0, 2))
                k = 0;
            else if (dist(0, 2) >= dist(0, 1))
                k = 1;
            const int i = (k + 1) % 3, j = (k + 2) % 3;
            for (size_t s = 0; s < streams.size(); s++)
            {
                const Stream& st = streams[s];
                std::vector<uint8_t>& out = expanded[s];
                const size_t stride = st.stride == 0 ? 0 : st.stride;
                auto vertex = [&](uint32_t idx) { return st.data.data() + size_t(idx) * stride; };
                for (uint32_t idx : {v[0], v[1], v[2], v[i], v[j]})
                    out.insert(out.end(), vertex(idx), vertex(idx) + stride);
                // fourth corner: start from the corner vertex, then derive the float elements
                const size_t fourth = out.size();
                out.insert(out.end(), vertex(v[k]), vertex(v[k]) + stride);
                for (const auto& e : desc.elements)
                {
                    if (e.slot != s || !IsFloatFormat(e.format))
                        continue;
                    for (uint32_t c = 0; c < Rhi::FormatBytes(e.format) / 4; c++)
                    {
                        float a, b, corner;
                        memcpy(&a, vertex(v[i]) + e.offset + 4 * c, 4);
                        memcpy(&b, vertex(v[j]) + e.offset + 4 * c, 4);
                        memcpy(&corner, vertex(v[k]) + e.offset + 4 * c, 4);
                        const float d = a + b - corner;
                        memcpy(out.data() + fourth + e.offset + 4 * c, &d, 4);
                    }
                }
            }
        }
        for (size_t s = 0; s < streams.size(); s++)
            streams[s].data = std::move(expanded[s]);
        indices.resize(size_t(rects) * 6);
        std::iota(indices.begin(), indices.end(), 0u);
        indexed = false;
        desc.topology = Rhi::Topology::TriangleList;
    }

    g.gpu = false;
    g.indexed = indexed;
    g.count = uint32_t(indices.size());
    g.cpu_indices = std::move(indices);
    for (auto& s : streams)
    {
        g.cpu_streams.push_back(std::move(s.data));
        g.cpu_strides.push_back(s.stride);
    }
    return true;
}
// The title's texture pool defragmentation: it moves textures with the GPU, by drawing points whose
// vertex shader (92D419C057DFED55, 682 draws in one frame between the logos and the loading screen)
// fetches 64 bytes and exports them to memory:
//     r8..r1 = the eight 16_16_16_16 integer fetches of vf95; r0.x = c255.w * (index - c7.x)
//     eA = r0.x * c255.xyxx + c6; eM0..eM3 = r8..r5; r0.x += c255.z; eA as before; eM0..eM3 = r4..r1
// c6 is the stream (Xenia xenos.h, xe_gpu_memexport_stream_t): dword 0 the destination address / 4
// with 01 on top, dword 2 the endianness and format (bits 8-13), dword 3 the count of elements.
// It is the only shader seen that exports to memory; the copy is done here on guest memory.
bool CommandProcessor::MemoryExportCopy(uint32_t opcode, uint32_t initiator)
{
    if (m_vs != 0x92D419C057DFED55ull)
        return false;
    uint32_t stream[4], origin, fetch[2];
    float scale[4];
    for (uint32_t i = 0; i < 4; i++)
    {
        stream[i] = R(0x4000 + 6 * 4 + i);
        const uint32_t v = R(0x4000 + 255 * 4 + i);
        memcpy(&scale[i], &v, 4);
    }
    origin = R(0x4000 + 7 * 4);
    fetch[0] = R(Reg::FETCH_CONSTANTS + 95 * 2), fetch[1] = R(Reg::FETCH_CONSTANTS + 95 * 2 + 1);
    const uint32_t count = initiator >> 16, format = (stream[2] >> 8) & 0x3F, endian = stream[2] & 7;
    // (A copy of more than 768 points is several draws, each starting at VGT_INDX_OFFSET.)
    const uint32_t first = IndexOffset(0, 2), bytes = count * 64;
    const uint32_t source = (fetch[0] & 0x1FFFFFFC) + first * 64, dest = ((stream[0] << 2) & 0x1FFFFFFF) + first * 64;
    // Fetched swapped in 32 bits with the halves exchanged, exported swapped in 16: the bytes unchanged.
    if (opcode != 0x36 && opcode != 0x22)
        return false;
    if ((initiator & 0x3F) != 1 || ((initiator >> 6) & 3) != 2 || origin != 0 || scale[2] != 4.0f || scale[3] != 8.0f || format != 26 ||
        (fetch[1] & 3) != 2 || endian != 1)
    {
        LogOnce("Memory export copy with an unexpected setup (stream %08X %08X %08X %08X, c7.x %08X, c255 %g %g %g %g, fetch %08X %08X, initiator %08X): not done",
                stream[0], stream[1], stream[2], stream[3], origin, double(scale[0]), double(scale[1]), double(scale[2]), double(scale[3]), fetch[0],
                fetch[1], initiator);
        return true;
    }
    const uint8_t* from = PhysicalRange(source, bytes);
    uint8_t* to = const_cast<uint8_t*>(PhysicalRange(dest, bytes));
    if (from == nullptr || to == nullptr)
    {
        LogOnce("Memory export copy 0x%08X to 0x%08X (%u bytes) is not in allocated physical memory: not done", source, dest, bytes);
        return true;
    }
    memmove(to, from, bytes);
    if (m_export_copies++ == 0)
        LOG_GPU(INFO, "Texture pool copies (memory export): first 0x%08X to 0x%08X, %u bytes", source, dest, bytes);
    // Textures at the destination are checked in full at their next use.
    for (auto& [key, gt] : m_guest_textures)
        if (std::get<0>(key) < dest + bytes && std::get<0>(key) + kTextureSpan > dest)
            gt.checked_frame = ~0ull, gt.full_frame = 0, gt.sampled = 0;
    return true;
}

void CommandProcessor::RenderDraw(uint32_t opcode, const uint32_t* data, uint32_t count, uint32_t initiator,
                                  const CompiledShader& vs, const CompiledShader& ps)
{
    using namespace Reg;
    // The draw's setup (its vertex and texture uploads, the snapshot copies) and the draw,
    // under one marker while a capture tool is loaded or the frame is traced (as the per-draw
    // marker below; the GPU marker log turns it on too).
    std::optional<Rhi::ScopedMarker> draw_marker;
    if (DrawMarkersWanted() || Tracing())
        draw_marker.emplace(*m_device, "Draw");
    const uint32_t prim = initiator & 0x3F, index_count = initiator >> 16;
    if (index_count == 0)
    {
        if (Tracing())
            LOG_GPU(INFO, "  draw %u not rendered (line %d)", m_draw_in_frame, __LINE__);
        return; // VERIFIED_NOOP: a draw of zero vertices draws nothing.
    }

    if (MemoryExportCopy(opcode, initiator))
        return;

    // Geometry: fans, quads and rectangle lists are rebuilt on the CPU; everything else draws
    // straight from cached GPU copies of the guest's vertex and index buffers.
    Geometry& g = m_geometry; // kept between draws for its lists' memory
    g.Clear();
    const bool cpu_path = prim == 0x05 || prim == 0x08 || prim == 0x0D;
    if (cpu_path && vs.translation.reads_index)
        LogOnce("VS %016llX works from the vertex index in a draw rebuilt on the CPU (type %u): not supported yet",
                static_cast<unsigned long long>(m_vs), prim);
    if (!(cpu_path ? CpuGeometry(opcode, data, count, initiator, vs, g) : GpuGeometry(opcode, data, count, initiator, vs, g)))
    {
        if (Tracing())
            LOG_GPU(INFO, "  draw %u not rendered (line %d)", m_draw_in_frame, __LINE__);
        return;
    }
    Rhi::PipelineDesc& desc = g.desc;
    if (ClearColourThroughDepth(prim, g))
        return;
    if (!EnsureTargets())
    {
        if (Tracing())
            LOG_GPU(INFO, "  draw %u not rendered (line %d)", m_draw_in_frame, __LINE__);
        return;
    }
    if (const uint32_t pitch = R(RB_SURFACE_INFO) & 0x3FFF; pitch != kTitleWidth && !m_own_surface && !m_pitch_logged[pitch])
    {
        m_pitch_logged[pitch] = true; // most draws of a frame can come here: no formatting for each
        LogOnce("Render target pitch %u drawn into the %ux%u logical target", pitch, kTitleWidth, kTitleHeight);
    }
    if (const uint32_t format = (R(RB_COLOR_INFO) >> 16) & 0xF; format > 1)
        LogOnce("Render target format %u drawn as 8_8_8_8", format);
    // RB_DEPTHCONTROL (registers.h): stencil_enable 0, z_enable 1, z_write_enable 2, zfunc 4-6
    // (CompareFunction, the same order as Rhi::CompareFunc).
    const uint32_t depth_control = R(RB_DEPTHCONTROL);
    desc.depth_format = Rhi::Format::D32_FLOAT_S8;
    desc.depth_test = (depth_control & 2) != 0;
    desc.depth_write = desc.depth_test && (depth_control & 4) != 0;
    desc.depth_func = Rhi::CompareFunc((depth_control >> 4) & 7);
    // A draw that tests depth without writing it at exactly the cleared depth: BlitzWare's
    // full-screen composites sit on the far plane (z_clip == w) of a reversed-Z viewport and
    // test GREATER against the 0 the band clear left; the console's arithmetic lands them just
    // above it, the host's exactly on it (Big Bumpin's top band, Sneak King's movies,
    // docs/phase2-first-frame.md). Such draws accept the tie: GREATER -> GEQUAL, LESS -> LEQUAL.
    // Draws that write depth keep the strict test (ties there decide which surface wins).
    if (desc.depth_test && !desc.depth_write)
    {
        if (desc.depth_func == Rhi::CompareFunc::Greater)
            desc.depth_func = Rhi::CompareFunc::GreaterEqual;
        else if (desc.depth_func == Rhi::CompareFunc::Less)
            desc.depth_func = Rhi::CompareFunc::LessEqual;
    }
    // PA_CL_CLIP_CNTL clip_disable (bit 16): no clipping, so no depth clipping either (the
    // depth is clamped to the viewport's range instead), as Xenia.
    desc.depth_clip = (R(PA_CL_CLIP_CNTL) & (1u << 16)) == 0;
    // Stencil (registers.h): backface_enable 7; front stencilfunc 8-10, stencilfail 11-13,
    // stencilzpass 14-16, stencilzfail 17-19; the back-face set at 20-31 in the same order,
    // used only with backface_enable. RB_STENCILREFMASK (0x210D; _BF 0x210C): ref 0-7,
    // mask 8-15, write mask 16-23.
    uint8_t stencil_ref = 0;
    desc.stencil_test = (depth_control & 1) != 0;
    if (desc.stencil_test)
    {
        auto face = [](uint32_t bits) {
            return Rhi::StencilFace{Rhi::CompareFunc(bits & 7), Rhi::StencilOp((bits >> 3) & 7), Rhi::StencilOp((bits >> 9) & 7),
                                    Rhi::StencilOp((bits >> 6) & 7)};
        };
        desc.front = face(depth_control >> 8);
        desc.back = (depth_control & 0x80) != 0 ? face(depth_control >> 20) : desc.front;
        const uint32_t refmask = R(RB_STENCILREFMASK);
        stencil_ref = uint8_t(refmask);
        desc.stencil_read_mask = uint8_t(refmask >> 8);
        desc.stencil_write_mask = uint8_t(refmask >> 16);
        if ((depth_control & 0x80) != 0 && (R(RB_STENCILREFMASK_BF) & 0xFFFFFF) != (refmask & 0xFFFFFF))
            LogOnce("Back-face stencil reference/masks %08X differ from the front's %08X: the front's are used for both",
                    R(RB_STENCILREFMASK_BF), refmask);
    }

    // Pipeline state: cull, blend, colour mask.
    const uint32_t mode_cntl = R(PA_SU_SC_MODE_CNTL);
    if ((mode_cntl & 3) == 3)
    {
        if (Tracing())
            LOG_GPU(INFO, "  draw %u not rendered (line %d)", m_draw_in_frame, __LINE__);
        return; // VERIFIED_NOOP: both faces culled draws nothing.
    }
    if (prim != 0x08)
        desc.cull = (mode_cntl & 1) != 0 ? Rhi::CullMode::Front : (mode_cntl & 2) != 0 ? Rhi::CullMode::Back : Rhi::CullMode::None;
    desc.front_ccw = (mode_cntl & 4) == 0; // registers.h: face 0 = front is CCW
    const uint32_t blend = R(RB_BLENDCONTROL0);
    bool constant = false;
    desc.src = BlendFactor(blend & 0x1F, constant);
    desc.op = BlendOp((blend >> 5) & 7);
    desc.dst = BlendFactor((blend >> 8) & 0x1F, constant);
    desc.src_alpha = BlendFactor((blend >> 16) & 0x1F, constant);
    desc.op_alpha = BlendOp((blend >> 21) & 7);
    desc.dst_alpha = BlendFactor((blend >> 24) & 0x1F, constant);
    desc.blend = !(desc.src == Rhi::BlendFactor::One && desc.dst == Rhi::BlendFactor::Zero && desc.op == Rhi::BlendOp::Add &&
                   desc.src_alpha == Rhi::BlendFactor::One && desc.dst_alpha == Rhi::BlendFactor::Zero &&
                   desc.op_alpha == Rhi::BlendOp::Add);
    if (constant)
        LogOnce("Blend control %08X uses constant factors: blend constant not implemented yet", blend);
    desc.write_mask = (R(RB_MODECONTROL) & 7) == 5 ? 0 : uint8_t(R(RB_COLOR_MASK) & 0xF);
    desc.vertex_shader = &vs.bytecode;
    desc.pixel_shader = &ps.bytecode;
    desc.color_format = m_rt->GetFormat();

    // Per-object motion: scene draws that write depth, unblended, take the motion variants and
    // write the motion target too. Blended draws (glass, smoke, particles) and those that write
    // no depth (shadow volumes, decals) leave the motion of what is behind them.
    NoteSceneSurface(prim, desc);
    const bool scaled = ScaledDraw();
    // An upscaler wants the textures of the scene it is given as sharp as at the display's size, and one
    // level more (AMD's, Intel's and NVIDIA's guides): log2(render size / display size) - 1. In
    // quarters, so that dynamic resolution needs few samplers.
    m_mip_bias = m_upscaler != nullptr && (scaled || SceneDraw())
                     ? std::round(4.0f * std::log2(float(scaled ? m_render_size[0] : RenderWidth()) / float(RenderWidth()))) / 4.0f - 1.0f
                     : 0.0f;
    const bool scene_draw = scaled || SceneDraw();
    bool motion = false;
    // With the element masks on, the scene's draws take the variants without an upscaler too:
    // their motion target carries the arms flag (element_masks.h).
    const bool masks_scene = Port::Config::Get().MasksWanted() && SceneCameraDraw();
    if (m_object_motion && (scene_draw || masks_scene) && desc.depth_write && !desc.blend && desc.write_mask != 0 && prim != 0x08)
    {
        const CompiledShader* mvs = GetMotionShader(false, vs, m_vs);
        const CompiledShader* mps = mvs != nullptr ? GetMotionShader(true, ps, m_ps) : nullptr;
        if (mps != nullptr && m_object_motion_rt != nullptr)
        {
            desc.vertex_shader = &mvs->bytecode;
            desc.pixel_shader = &mps->bytecode;
            desc.second_format = Rhi::Format::R16G16B16A16_FLOAT;
            motion = true;
        }
    }

    const bool second = !motion && SecondTarget(ps, desc);
    if (second)
        desc.second_format = m_rt1->GetFormat();

    std::string& key = m_pipeline_key;
    key.clear();
    Append(key, desc.vertex_shader);
    Append(key, desc.pixel_shader);
    for (const auto& e : desc.elements)
        Append(key, e);
    Append(key, desc.topology);
    Append(key, desc.cull);
    Append(key, desc.front_ccw);
    Append(key, desc.blend);
    for (auto f : {desc.src, desc.dst, desc.src_alpha, desc.dst_alpha})
        Append(key, f);
    Append(key, desc.op);
    Append(key, desc.op_alpha);
    Append(key, desc.write_mask);
    Append(key, desc.color_format);
    Append(key, desc.second_format);
    Append(key, desc.depth_test);
    Append(key, desc.depth_write);
    Append(key, desc.depth_func);
    Append(key, desc.depth_clip);
    // Traced sun shadows: mark the pixels of materials with their own shadow rule.
    if (m_rt_shadows && m_observer != nullptr && !desc.stencil_test && desc.depth_write && !desc.blend && desc.write_mask != 0 &&
        !Video::ShadowMaterials().empty())
    {
        desc.stencil_test = true;
        desc.front = desc.back = Rhi::StencilFace{Rhi::CompareFunc::Always, Rhi::StencilOp::Keep, Rhi::StencilOp::Keep,
                                                  Rhi::StencilOp::Replace};
        for (const Video::ShadowMaterial& m : Video::ShadowMaterials())
            if (m.pixel_shader == m_ps)
            {
                stencil_ref = kShadowMaterialStencil;
                if (m.colour_register >= 0)
                    for (uint32_t i = 0; i < 3; i++)
                        m_shadow_material_colour[i] = std::clamp(RegFloat(0x4400 + 4 * uint32_t(m.colour_register) + i), 0.0f, 1.0f);
            }
    }
    Append(key, desc.stencil_test);
    if (desc.stencil_test)
    {
        Append(key, desc.front);
        Append(key, desc.back);
        Append(key, desc.stencil_read_mask);
        Append(key, desc.stencil_write_mask);
    }
    auto [pipeline_it, created] = m_pipelines.try_emplace(key);
    if (created)
    {
        const auto t0 = std::chrono::steady_clock::now();
        pipeline_it->second = m_device->CreatePipeline(desc);
        m_work_frame.pipeline_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        m_work_frame.pipelines++;
        if (pipeline_it->second == nullptr)
            LOG_GPU(ERROR, "  for VS %016llX PS %016llX", static_cast<unsigned long long>(m_vs),
                    static_cast<unsigned long long>(m_ps));
    }
    if (pipeline_it->second == nullptr)
    {
        if (Tracing())
            LOG_GPU(INFO, "  draw %u not rendered (line %d)", m_draw_in_frame, __LINE__);
        return; // creation failure logged by the device
    }

    // Shared constants: texture and sampler indices for s0-s15, then c16-c19
    // (xenos_shader_common.h).
    uint32_t shared[220] = {}; // c30-c45: texture and sampler indices for s16-s31
    memcpy(&shared[184], g.pull, sizeof(g.pull)); // c46-c53: g_VertexPull
    shared[216] = g.index_offset;                 // c54: g_VertexIndexing
    shared[217] = g.patch_segments;
    // c20-c27: the 32 loop constants, for loops whose count the shader reads at run time
    // (xenosLoopCount, xenos_shader_common.h).
    for (uint32_t i = 0; i < 32; i++)
        shared[80 + i] = R(0x4908 + i); // SHADER_CONSTANT_LOOP_00 + i
    for (uint32_t i = 0; i < 8; i++)
        shared[112 + i] = R(0x4900 + i); // c28-c29: SHADER_CONSTANT_BOOL_000_031 + i
    bool reads_resolved = false; // a resolve target is sampled (post-processing, element_masks.h)
    // The vertex shader's texture fetches, then the pixel shader's (no copy into one list).
    for (const std::vector<uint32_t>* list : {&vs.translation.texture_fetches, &ps.translation.texture_fetches})
        for (uint32_t n : *list)
    {
        if (n >= 32)
        {
            LogOnce("Texture fetch constant %u: only 0-31 exist", n);
            continue;
        }
        uint32_t kind = 0;
        const uint32_t index = BindTexture(n, shared[(n < 16 ? 48 : 120 + 48 - 16) + n], kind);
        // The fetch constant's exp_adjust (dword 3 bits 13-18, signed): the texel times 2^n, carried
        // in the index's top six bits (xenosTextureScale). The HDR scene is resolved divided by 8
        // or 32 (Resolve's exponent) and fetched multiplied back.
        const uint32_t exponent = index != 0 ? (R(Reg::FETCH_CONSTANTS + 6 * n + 3) >> 13) & 0x3F : 0;
        const uint32_t gamma = index != 0 && TextureGamma(n) ? 1u << 24 : 0; // (xenosTextureValue)
        shared[(n < 16 ? 0 : 120 - 16) + 16 * kind + n] = index | gamma | exponent << 26;
        if (kind == 0 && (R(Reg::FETCH_CONSTANTS + 6 * n + 1) & 0x400) != 0) // stacked: fetched with three coordinates
            shared[(n < 16 ? 0 : 120 - 16) + 16 + n] = BindStack(n) | exponent << 26; // (bits 19-25 are its own)
        reads_resolved = reads_resolved || m_resolved.count(R(Reg::FETCH_CONSTANTS + 6 * n + 1) & 0x1FFFF000) != 0;
        if (Tracing())
        {
            const uint32_t base = R(Reg::FETCH_CONSTANTS + 6 * n + 1) & 0x1FFFF000;
            const uint32_t size = R(Reg::FETCH_CONSTANTS + 6 * n + 2);
            LOG_GPU(INFO, "  tf%u: base %08X%s, %s texture %u, sampler %u, guest size %ux%u, format %u", n, base,
                    m_resolved.count(base) ? " (resolved)" : "", kind == 0 ? "2D" : kind == 1 ? "3D" : "cube", index, shared[(n < 16 ? 48 : 120 + 48 - 16) + n],
                    (size & 0x1FFF) + 1, ((size >> 13) & 0x1FFF) + 1, R(Reg::FETCH_CONSTANTS + 6 * n + 1) & 0x3F);
        }
    }
    // Alpha test (RB_COLORCONTROL alpha_func bits 0-2, enable bit 3; the translated shader
    // compares alpha with RB_ALPHA_REF in xenosAlphaTest). Only in color + depth mode: in
    // depth-only mode (RB_MODECONTROL.edram_mode 5) the pixel shader does not run, so nothing
    // it computes can reject a pixel (Xenia draw_util IsPixelShaderNeededWithRasterization).
    // Sneak King's stencil-shadow quads (VS 760AACF6212E632C, depth-only, alpha test NOTEQUAL
    // 0, vertex alpha 0) must still write stencil.
    uint32_t spec = 0;
    float alpha_threshold = 0.0f;
    uint32_t alpha_func = 7;
    const bool depth_only = (R(RB_MODECONTROL) & 7) == 5;
    if (const uint32_t cc = R(RB_COLORCONTROL); (cc & 8) != 0 && !depth_only)
    {
        const uint32_t func = cc & 7;
        const float ref = RegFloat(RB_ALPHA_REF);
        if (func == 0)
        {
            if (Tracing())
                LOG_GPU(INFO, "  draw %u not rendered (line %d)", m_draw_in_frame, __LINE__);
            return; // VERIFIED_NOOP: alpha test "never" rejects every pixel.
        }
        if (func != 7) // 7: always
        {
            spec |= 2; // SPEC_CONSTANT_ALPHA_TEST
            alpha_threshold = ref;
            alpha_func = func; // xenosAlphaTest (xenos_shader_common.h)
        }
    }
    // k_2_10_10_10_FLOAT (3) and its form that blends as 16 bits (12), which the scene is drawn into
    if (const uint32_t info = R(RB_COLOR_INFO), format = info >> 16 & 0xF; (format == 3 || format == 12) && (info >> 20 & 0x3F) == 0)
        spec |= 32; // SPEC_CONSTANT_FLOAT10_TARGET
    memcpy(&shared[68], &alpha_threshold, 4); // c17.x
    shared[69] = spec;                        // c17.y
    shared[71] = alpha_func;                  // c17.w
    // Viewport transform (PA_CL_VTE_CNTL enables, PA_CL_VPORT_*), folded into clip space for
    // the logical target; PA_SU_VTX_CNTL.pix_center 0 (D3D) puts pixel centres on integers.
    const uint32_t vte = R(PA_CL_VTE_CNTL);
    // A clear through another MSAA view of the logical surface's eDRAM: its pixels are scaled
    // into the logical target's (SurfaceViewScale; viewport below, scissor further down), at
    // the render resolution too: there, unmapped, the tile clear through the 4xMSAA view left
    // render pixels 213-427 of each tile (Quality) holding the last frame's colour and depth.
    float view_kx = 1.0f, view_ky = 1.0f;
    SurfaceViewScale(prim, desc, view_kx, view_ky);
    float scale[3], offset[3];
    for (uint32_t a = 0; a < 3; a++)
    {
        scale[a] = (vte & (1u << (2 * a))) != 0 ? RegFloat(PA_CL_VPORT_XSCALE + 2 * a) : 1.0f;
        offset[a] = (vte & (2u << (2 * a))) != 0 ? RegFloat(PA_CL_VPORT_XSCALE + 2 * a + 1) : 0.0f;
    }
    const float half = (R(PA_SU_VTX_CNTL) & 1) == 0 ? 0.5f : 0.0f;
    const float W = float(TargetWidth()), H = float(TargetHeight());
    // At a lower render resolution (upscaler modes) the logical target's picture is drawn into
    // its top-left RW x RH pixels: the same clip space, a smaller viewport and scissor.
    float surface_kx = 1.0f, surface_ky = 1.0f;
    SurfaceScale(uint32_t(float(R(RB_SURFACE_INFO) & 0x3FFF) * view_kx + 0.5f), surface_kx, surface_ky);
    const float RW = scaled ? float(m_render_size[0]) : W * surface_kx, RH = scaled ? float(m_render_size[1]) : H * surface_ky;
    shared[70] = ((vte >> 8) & 1) | (((vte >> 9) & 1) << 1) | (((vte >> 10) & 1) << 2); // c17.z
    float ndc_scale[4] = {2.0f * scale[0] * view_kx / W, -2.0f * scale[1] * view_ky / H, scale[2], 0.0f};
    float ndc_offset[4] = {2.0f * (offset[0] + half) * view_kx / W - 1.0f, 1.0f - 2.0f * (offset[1] + half) * view_ky / H, offset[2],
                           0.0f};
    // Polygon offset (PA_SU_SC_MODE_CNTL bit 11 for front faces, 12 for back faces), in units of the depth
    // itself: Downpour's decals lie on the walls' own triangles, cut to size, and without it whole
    // triangles of a crack lose the depth test against the wall.
    if (const uint32_t mode = R(PA_SU_SC_MODE_CNTL); (mode & (3u << 11)) != 0)
    {
        const uint32_t face = (mode & (1u << 11)) != 0 ? 0 : 2;
        ndc_offset[2] += RegFloat(PA_SU_POLY_OFFSET_FRONT_OFFSET + face);
        if (const float slope = RegFloat(PA_SU_POLY_OFFSET_FRONT_SCALE + face); slope != 0.0f)
            LogOnce("Polygon offset by the slope (%g) is not supported yet: only its constant part is", slope);
    }
    // Screen-space passes drawn with the scene (no depth test: Condemned 2's per-tile glow and
    // motion-blur composite, pixel shader 588A.., which also reads the last frame's composite)
    // are not moved: they sample the already jittered scene, and moved they shifted the
    // after-image a little more each frame.
    if ((scaled ? prim != 0x08 : JitterDraw(prim)) && desc.depth_test)
    {
        // Moves the picture by m_jitter render pixels (+x right, +y down): clip xy += offset * w.
        ndc_offset[0] += 2.0f * m_jitter[0] / RW;
        ndc_offset[1] -= 2.0f * m_jitter[1] / RH;
        m_jittered = true;
    }
    // A 16:9 picture stretched over a wider target (Port::SetPillarboxedPicture: Big Bumpin's and
    // Sneak King's movies and menu backdrops, a 1280x720 texture in fetch constant 0 drawn with
    // the viewport over the whole logical target): drawn 16:9, centred (letterboxed on a taller
    // target, 16:10). The bars stay as the title cleared them (its first band's clear, then the
    // bands' clears, CarryBandClear). Draws into a smaller surface (the movie's own 1280x720
    // one) keep their viewport.
    PictureFit fit = PillarboxedDraw(W, H, scale, offset, m_picture_drawn);
    if (VideoPlanesBound()) // a movie: 16:9 in the middle, over the black the title clears first
    {
        fit = TitleScreenFit(RW, RH);
        m_picture_drawn = true;
    }
    // (Only that quad: the front end also puts the picture on a panel of its 3D scene, which the
    // widescreen camera already keeps in shape.)
    const bool hud_picture = m_ps == 0xF6B806012F8B5822ull && m_vs == 0x19086831E4AF6FAAull && HudPictureBound();
    if (hud_picture || (m_ps == 0xBD12650C6E9856BAull && CreditPictureBound())) // in shape, centred
        fit = TitleScreenFit(RW, RH);
    ndc_scale[0] *= fit.x;
    ndc_offset[0] *= fit.x;
    ndc_scale[1] *= fit.y;
    ndc_offset[1] *= fit.y;
    memcpy(&shared[72], ndc_scale, 16);  // c18
    memcpy(&shared[76], ndc_offset, 16); // c19
    // Ray-traced reflections (xenos_shader_common.h): scene draws whose pixel shader samples a
    // cube map trace the reflection ray instead and take the colour of the surface it hits.
    // Not in additive (ONE + ONE) draws: in Condemned 2 those are the per-light passes, whose
    // cube map is looked up along the light's direction (the light's own cube), not a reflected
    // view ray; traced, the lamp-lit bricks of Rock Bottom turned yellow. The reflective
    // materials (a reflect() of the view ray, then tfetchCube) draw unblended.
    const bool additive = desc.blend && desc.src == Rhi::BlendFactor::One && desc.dst == Rhi::BlendFactor::One;
    if (m_rt_reflections && m_observer != nullptr && ps.translation.samples_cube && !additive && (scene_draw || SceneCameraDraw()) &&
        RtReflectionsBound(RW, RH))
        shared[69] |= 4; // SPEC_CONSTANT_RT_REFLECTIONS
    // Ray-traced shadows (xenos_shader_common.h, xenosShadowTap): the shader that darkens the picture under a
    // character by its shadow map asks rays instead, stopped by the objects in that map (the
    // scenery's shadows are in its light maps). The one that shades a real light, E385B54BD0435AF2, asks
    // everything. A shadow whose character is out of the picture, so not in the traced scene, keeps its map.
    if (m_rt_shadows && m_observer != nullptr)
    {
        if (ps.translation.shadow_map)
        {
            const bool traced = SceneCameraDraw() && ShadowCastersCaptured() && RtReflectionsBound(RW, RH);
            if (traced)
                shared[69] |= m_ps == 0xE385B54BD0435AF2ull ? 24 : 8 | ShadowGroup() << 20; // SPEC_CONSTANT_RT_SHADOW, _ALL
            m_shadow_map_used = true;
            (traced ? m_traced_shadows : m_map_shadows)++;
            if ((m_traced_shadows + m_map_shadows) % 6000 == 1)
                LOG_GPU(INFO, "Ray-traced shadows: %llu shadows traced, %llu kept as shadow maps (characters out of the picture)",
                        static_cast<unsigned long long>(m_traced_shadows), static_cast<unsigned long long>(m_map_shadows));
        }
        else if (desc.write_mask == 0 && desc.depth_write && prim == 0x04 && g.gpu && g.indexed && m_scene_rows.count(SurfaceRow()) == 0)
            NoteShadowMapDraw(g);
    }

    for (uint32_t s = 0; s < 2; s++)
        if (const uint32_t version = Video::ShaderConstantsVersion(s); version != m_constants_version[s])
        {
            Video::ReadRegisters(s == 0 ? ALU_CONSTANTS_VS : ALU_CONSTANTS_PS, 1024, m_constants[s]);
            m_constants_version[s] = version;
        }
    const uint32_t (&vs_constants)[1024] = m_constants[0], (&ps_constants)[1024] = m_constants[1];
    if (m_vs == 0x91FE39D430D420CEull && reads_resolved)
        NoteMenuSurface(vs.translation.vertex_fetches, vs_constants, ndc_scale, ndc_offset);
    // Per-object motion: from this scene draw's clip space to its previous one.
    ObjectMotionShader::Block motion_block{};
    if (motion && !vs.translation.reads_index && NoteObjectDraw(g, vs_constants, motion_block.to_previous))
        motion_block.params[0] = 1.0f;

    // Scissor (logical coordinates; the window offset is not applied, see the file comment).
    // (A view-mapped clear's scissor is in its own surface's pixels: scaled like its viewport.)
    const uint32_t tl = R(PA_SC_WINDOW_SCISSOR_TL), br = R(PA_SC_WINDOW_SCISSOR_BR);
    auto sx = [&](uint32_t v) { return std::min(uint32_t(float(v & 0x3FFF) * view_kx), TargetWidth()); };
    auto sy = [&](uint32_t v) { return std::min(uint32_t(float(v & 0x3FFF) * view_ky), TargetHeight()); };
    const int32_t left = int32_t(sx(tl)), top = int32_t(sy(tl >> 16));
    const int32_t right = int32_t(sx(br)), bottom = int32_t(sy(br >> 16));
    if (right <= left || bottom <= top)
    {
        if (Tracing())
            LOG_GPU(INFO, "  draw %u not rendered (line %d)", m_draw_in_frame, __LINE__);
        return; // VERIFIED_NOOP: an empty scissor rectangle draws nothing.
    }

    // Predicated tiling (file comment): the tiles' logical x positions, and the clears that the
    // title draws between tiles in eDRAM coordinates, at every one of them (TileClearShifts).
    const int32_t window_x = Signed15(R(PA_SC_WINDOW_OFFSET));
    if (window_x < 0 && std::find(m_tile_x.begin(), m_tile_x.end(), -window_x) == m_tile_x.end())
        m_tile_x.push_back(-window_x);
    const std::vector<int32_t> tile_shifts = TileClearShifts(prim, desc, br);

    // A debug marker per draw, only while a capture tool is loaded (DrawMarkersWanted) or the
    // frame is traced: nothing else reads them, and naming and recording one per draw is work
    // on the GPU thread at every draw (7,700 a frame at Pocketbike Racer's full grid).
    std::optional<Rhi::ScopedMarker> marker;
    if (DrawMarkersWanted() || Tracing())
    {
        char name[96];
        snprintf(name, sizeof(name), "Draw %u: prim %u, %u vertices, VS %04llX PS %04llX", m_draw_in_frame, prim, g.count,
                 static_cast<unsigned long long>(m_vs >> 48), static_cast<unsigned long long>(m_ps >> 48));
        marker.emplace(*m_device, name);
    }
    const auto host_rect = [&](const Rhi::Rect& r) {
        const Rhi::Rect h = ToHost(r, surface_kx, surface_ky);
        return scaled ? ScaleRect(h) : h;
    };
    const Rhi::Rect scissor = host_rect({left, top, right, bottom});
    // Soft shadows: the light's draws are noted (and drawn as usual); any other draw that
    // writes colour first weighs them by the light's visibility (FlushShadowLight).
    const bool shadow_light_draw = m_shadow_light.active && ShadowLightDraw(desc, stencil_ref, scissor);
    if (m_shadow_light.active && !shadow_light_draw && desc.write_mask != 0)
        FlushShadowLight();
    // Ray-traced ambient occlusion and global illumination, applied once the tile's base pass
    // is drawn.
    // Ray-traced sun shadows (titles lit from draw constants: no light passes or volumes).
    if ((m_rt_ao || m_rt_gi || m_rt_shadows) && m_observer != nullptr)
        RtBandDraw(desc.depth_write && !desc.blend && desc.write_mask != 0 && (scene_draw || SceneCameraDraw()),
                   desc.blend && desc.write_mask != 0, scissor, RW, RH);
    // Element masks: after the scene's resolve, a draw that reads no resolved texture is the
    // HUD's; the first in a tile copies the picture before it (element_masks.h). The title's post-processing
    // goes on in its float target (000302D0); the HUD comes after the gamma step, in 8_8_8_8 (000002D0).
    // Its on-screen tips are drawn into a texture of their own before the scene (resolved to 09690000) and
    // blended over the finished picture, so a blended draw there is the HUD's too: the post passes are opaque.
    const bool hud_target = ((R(RB_COLOR_INFO) >> 16) & 0xF) == 0;
    const bool post_pass = reads_resolved && !desc.blend;
    if (m_scene_resolved && hud_target && desc.write_mask != 0 && Port::Config::Get().MasksWanted())
        m_masks.NoteDraw(*m_rt, scissor, post_pass, !vs.translation.texture_fetches.empty() || !ps.translation.texture_fetches.empty());
    // Photo Mode with the HUD hidden: the HUD's draws (as the element masks find them) are left out.
    if (m_scene_resolved && hud_target && desc.write_mask != 0 && !post_pass && Port::Photo::HideHud())
        return; // VERIFIED_NOOP: Photo Mode hides the HUD; these draws are only the HUD.
    CarryBandClear();
    // A tile counts towards the scene (NoteSceneColourResolve) and its depth is the scene's only
    // once it has drawn with the scene camera: Big Bumpin' clears its full-size colour and depth
    // copies first, tile by tile (a clear rectangle and a colour and a depth resolve per tile).
    if (!m_scene_resolved && prim != 0x08 && desc.depth_test && SceneCameraDraw())
    {
        m_tile_scene_drawn = true;
        ++m_scene_draws_frame;
        // Its viewport z, for the scene depth copies (SceneBuffers::CaptureDepth).
        const uint32_t vte = R(PA_CL_VTE_CNTL);
        m_scene_depth_scale = (vte & (1u << 4)) != 0 ? RegFloat(PA_CL_VPORT_XSCALE + 4) : 1.0f;
        m_scene_depth_offset = (vte & (2u << 4)) != 0 ? RegFloat(PA_CL_VPORT_XSCALE + 5) : 0.0f;
    }
    if (motion)
    {
        m_device->SetRenderTargets(*m_rt, *m_object_motion_rt, m_depth.get());
        // w: the scene camera's near plane, for the arms flag (element_masks.h), with the masks on.
        // Not under a viewport that maps depth otherwise (Big Bumpin' and Sneak King: z scale -1,
        // offset 1): clip w - z is then not the near plane, and every scene pixel read as arms.
        const bool plain_depth = m_scene_depth_scale == 1.0f && m_scene_depth_offset == 0.0f;
        motion_block.params[1] = RW, motion_block.params[2] = RH;
        motion_block.params[3] = Port::Config::Get().MasksWanted() && plain_depth ? m_scene_near : 0.0f;
        m_device->SetConstants(Rhi::ConstantBlock::Previous, &motion_block, sizeof(motion_block));
    }
    else if (second)
        m_device->SetRenderTargets(*m_rt, *m_rt1, m_depth.get());
    else
        m_device->SetRenderTarget(*m_rt, m_depth.get());
    m_device->SetViewport(0.0f, 0.0f, RW, RH);
    m_device->SetScissor(scissor.left, scissor.top, scissor.right, scissor.bottom);
    m_device->SetPipeline(*pipeline_it->second);
    m_device->SetStencilRef(stencil_ref);
    m_device->SetConstants(Rhi::ConstantBlock::Vertex, vs_constants, sizeof(vs_constants));
    m_device->SetConstants(Rhi::ConstantBlock::Pixel, ps_constants, sizeof(ps_constants));
    m_device->SetConstants(Rhi::ConstantBlock::Shared, shared, sizeof(shared));
    if (g.gpu)
    {
        for (uint32_t s = 0; s < g.gpu_streams.size(); s++)
            m_device->SetVertexBuffer(s, *g.gpu_streams[s].buffer, 0, g.gpu_streams[s].buffer->Size(), g.gpu_streams[s].stride);
        if (g.gpu_index != nullptr)
            m_device->SetIndexBuffer(*g.gpu_index, 0, g.gpu_index->Size(), g.gpu_index32);
    }
    else
    {
        for (uint32_t s = 0; s < g.cpu_streams.size(); s++)
            m_device->SetVertexBuffer(s, g.cpu_streams[s].data(), uint32_t(g.cpu_streams[s].size()), g.cpu_strides[s]);
        if (g.indexed)
            m_device->SetIndexBuffer(g.cpu_indices.data(), uint32_t(g.cpu_indices.size() * 4), true);
    }
    if (g.indexed)
        m_device->DrawIndexed(g.count, int32_t(g.base_vertex));
    else
        m_device->Draw(g.count, g.base_vertex);
    // The HUD picture's outermost column (or row) carried on to the screen's edges: the pause menu's
    // black banner runs off both sides of a 16:9 screen, and the rest of the picture is clear there.
    // The quad is drawn so wide that only its edge texel falls inside the strip.
    if (hud_picture && fit.Fitted())
    {
        constexpr float WIDEN = 400.0f;
        const uint32_t axis = fit.x < 1.0f ? 0 : 1;
        const float f = axis == 0 ? fit.x : fit.y, size = axis == 0 ? RW : RH;
        for (const float side : {-1.0f, 1.0f}) // clip space: -1 is the left edge, or the bottom one
        {
            float strip_scale[4], strip_offset[4];
            memcpy(strip_scale, ndc_scale, 16);
            memcpy(strip_offset, ndc_offset, 16);
            strip_scale[axis] = ndc_scale[axis] / f * WIDEN;
            // The quad spans -WIDEN..WIDEN about its offset: its edge put on the screen's edge.
            strip_offset[axis] = ndc_offset[axis] / f * WIDEN + side - side * WIDEN;
            memcpy(&shared[72], strip_scale, 16);
            memcpy(&shared[76], strip_offset, 16);
            m_device->SetConstants(Rhi::ConstantBlock::Shared, shared, sizeof(shared));
            const int32_t low = int32_t(std::lround(size * (1.0f - f) / 2)), high = int32_t(std::lround(size * (1.0f + f) / 2));
            Rhi::Rect strip = scissor;
            if (axis == 0)
                (side < 0 ? strip.right : strip.left) = side < 0 ? low : high;
            else
                (side < 0 ? strip.top : strip.bottom) = side < 0 ? high : low;
            m_device->SetScissor(strip.left, strip.top, strip.right, strip.bottom);
            if (g.indexed)
                m_device->DrawIndexed(g.count, int32_t(g.base_vertex));
            else
                m_device->Draw(g.count, g.base_vertex);
        }
        memcpy(&shared[72], ndc_scale, 16);
        memcpy(&shared[76], ndc_offset, 16);
        m_device->SetScissor(scissor.left, scissor.top, scissor.right, scissor.bottom);
    }
    for (const int32_t dx : tile_shifts)
    {
        float shifted[4];
        memcpy(shifted, ndc_offset, sizeof(shifted));
        shifted[0] += 2.0f * float(dx) / W;
        memcpy(&shared[76], shifted, 16); // c19
        m_device->SetConstants(Rhi::ConstantBlock::Shared, shared, sizeof(shared));
        // (At the render resolution the shift is scaled too: shifted by logical pixels, the
        // second 21:9 tile's clear (x 544, DLSS Quality) started at render pixel 544, not 363,
        // and a strip of the quarter-size pass drawn before the scene stayed in the picture.)
        const Rhi::Rect logical_shifted{std::min(left + dx, int32_t(W)), top, std::min(right + dx, int32_t(W)), bottom};
        const Rhi::Rect shifted_scissor = host_rect(logical_shifted);
        m_device->SetScissor(shifted_scissor.left, shifted_scissor.top, shifted_scissor.right, shifted_scissor.bottom);
        if (g.indexed)
            m_device->DrawIndexed(g.count, int32_t(g.base_vertex));
        else
            m_device->Draw(g.count, g.base_vertex);
    }
    if (!tile_shifts.empty())
    {
        memcpy(&shared[76], ndc_offset, 16);
        m_device->SetScissor(scissor.left, scissor.top, scissor.right, scissor.bottom);
    }
    m_frame.rendered++;
    // Ray tracing: opaque scene geometry (scene_capture.h).
    // (Not a depth-only pass: its objects are drawn again with their materials.)
    if (m_observer != nullptr && g.gpu && !vs.translation.reads_index && (prim == 0x04 || prim == 0x06) && desc.depth_write && !desc.blend &&
        desc.write_mask != 0 &&
        (scene_draw || SceneCameraDraw()))
        CaptureDraw(g, vs, prim, vs_constants, ps_constants, shared, (spec & 2) != 0, ps);
    // Ray tracing: the lights of titles that light each draw from its constants.
    if (m_observer != nullptr && prim != 0x08 && SceneCameraDraw())
        CollectRegisterLights(vs_constants, vs);
    if (m_show_draw != 0 && m_draw_in_frame == m_show_draw)
    {
        if (m_draw_snapshot == nullptr || m_draw_snapshot->GetFormat() != m_rt->GetFormat() || m_draw_snapshot->Width() != m_rt->Width() ||
            m_draw_snapshot->Height() != m_rt->Height())
        {
            Rhi::TextureDesc td;
            td.width = m_rt->Width();
            td.height = m_rt->Height();
            td.format = m_rt->GetFormat();
            td.render_target = true;
            td.name = "draw snapshot";
            m_draw_snapshot = m_device->CreateTexture(td);
        }
        if (m_draw_snapshot != nullptr)
        {
            m_device->CopyTexture(*m_draw_snapshot, 0, 0, *m_rt, 0, 0, m_rt->Width(), m_rt->Height());
            m_front = m_draw_snapshot.get();
        }
    }
    if (Tracing())
    {
        // The constants as uploaded.
        const auto c = [&](uint32_t n, uint32_t k) {
            float f;
            memcpy(&f, &vs_constants[4 * n + k], 4);
            return double(f);
        };
        LOG_GPU(INFO, "  draw %u rendered: %u %s, scissor (%d,%d)-(%d,%d), window x %d, also at %zu tile x, colour %08X depth %08X surface %08X, VS %016llX c255 (%g %g %g %g) c0 (%g %g %g %g) c3 (%g %g %g %g)",
                m_draw_in_frame, g.count, g.indexed ? "indices" : "vertices", left, top, right, bottom, window_x, tile_shifts.size(),
                R(RB_COLOR_INFO), R(RB_DEPTH_INFO), R(RB_SURFACE_INFO),
                static_cast<unsigned long long>(m_vs), c(255, 0), c(255, 1),
                c(255, 2), c(255, 3), c(0, 0), c(0, 1), c(0, 2), c(0, 3), c(3, 0), c(3, 1), c(3, 2), c(3, 3));
        // The first vertices of draws rebuilt on the CPU (rectangles, quads), as floats.
        if (!g.cpu_streams.empty() && g.cpu_strides[0] >= 8)
        {
            std::string values;
            const uint32_t dwords = g.cpu_strides[0] / 4;
            for (uint32_t v = 0; v < 6 && size_t(v + 1) * g.cpu_strides[0] <= g.cpu_streams[0].size(); v++)
            {
                values += " [";
                for (uint32_t k = 0; k < dwords && k < 8; k++)
                {
                    float f;
                    memcpy(&f, g.cpu_streams[0].data() + size_t(v) * g.cpu_strides[0] + 4 * k, 4);
                    char text[32];
                    snprintf(text, sizeof(text), "%s%g", k != 0 ? " " : "", double(f));
                    values += text;
                }
                values += "]";
            }
            LOG_GPU(INFO, "    vertices%s", values.c_str());
            LOG_GPU(INFO, "    ndc scale (%g %g %g) offset (%g %g %g), vte flags %u", double(ndc_scale[0]), double(ndc_scale[1]), double(ndc_scale[2]),
                    double(ndc_offset[0]), double(ndc_offset[1]), double(ndc_offset[2]), shared[70]);
        }
        // Lighting passes (docs/phase5-rt.md, hybrid RT): the blend, and any constant that holds
        // one of the frame's lights' world positions bit for bit (world geometry's light draws).
        std::vector<Video::SceneLight> lights;
        Video::GetSceneLights(m_last_swap + 1, lights);
        std::string found;
        for (size_t l = 0; l < lights.size(); l++)
            for (uint32_t n = 0; n < 256; n++)
            {
                if (memcmp(&vs_constants[4 * n], lights[l].position, 12) == 0)
                    found += " light " + std::to_string(l) + " in VS c" + std::to_string(n) + ";";
                if (memcmp(&ps_constants[4 * n], lights[l].position, 12) == 0)
                    found += " light " + std::to_string(l) + " in PS c" + std::to_string(n) + ";";
            }
        LOG_GPU(INFO, "    blend %d (src %d dst %d op %d), depth test %d write %d, write mask %X, alpha test %d, PS %016llX;%s",
                desc.blend ? 1 : 0, int(desc.src), int(desc.dst), int(desc.op), desc.depth_test ? 1 : 0, desc.depth_write ? 1 : 0,
                desc.write_mask, (spec & 2) != 0 ? 1 : 0, static_cast<unsigned long long>(m_ps), found.c_str());
    }
}


// The lights a draw's vertex constants hold (Video::LightRegisterLayout, set by the title's
// patches/<game>/scene_lights.cpp), each added once a frame. A layout is taken only if every
// value looks like one: whole counts within the slots, unit directions, colours 0 to 16.
namespace
{
// Gauss-Jordan with partial pivoting; false if singular.
bool InvertMatrix4(const double (&m)[16], double (&out)[16])
{
    double a[4][8];
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 8; c++)
            a[r][c] = c < 4 ? m[r * 4 + c] : (c - 4 == r ? 1.0 : 0.0);
    for (int c = 0; c < 4; c++)
    {
        int pivot = c;
        for (int r = c + 1; r < 4; r++)
            if (std::fabs(a[r][c]) > std::fabs(a[pivot][c]))
                pivot = r;
        if (std::fabs(a[pivot][c]) < 1e-12)
            return false;
        for (int k = 0; k < 8; k++)
            std::swap(a[c][k], a[pivot][k]);
        const double d = a[c][c];
        for (int k = 0; k < 8; k++)
            a[c][k] /= d;
        for (int r = 0; r < 4; r++)
            if (r != c)
            {
                const double f = a[r][c];
                for (int k = 0; k < 8; k++)
                    a[r][k] -= f * a[c][k];
            }
    }
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 4; c++)
            out[r * 4 + c] = a[r][c + 4];
    return true;
}
} // namespace

void CommandProcessor::CollectRegisterLights(const uint32_t* vs_constants, const CompiledShader& vs)
{
    const std::vector<Video::LightRegisterLayout>& layouts = Video::LightRegisterLayouts();
    if (layouts.empty())
        return;
    const uint64_t frame = m_last_swap + 1;
    if (m_register_lights_frame != frame)
    {
        m_register_lights_frame = frame;
        m_register_lights.clear();
        m_register_light_draws.clear();
        m_register_light_object.clear();
        m_sun_share_sum = 0.0;
        for (double& c : m_sun_share_rgb_sum)
            c = 0.0;
        m_sun_share_count = 0;
        // Clip to world (for lights in an object's space): the scene camera's world_to_clip, inverted.
        Video::SceneCamera camera;
        m_register_clip_ok = false;
        if (Video::GetSceneCamera(frame, camera))
        {
            double w[16];
            for (int i = 0; i < 16; i++)
                w[i] = camera.world_to_clip[i];
            m_register_clip_ok = InvertMatrix4(w, m_register_clip_to_world);
        }
    }
    auto reg = [&](uint32_t n, float out[4]) {
        if (n < 256)
            memcpy(out, &vs_constants[4 * n], 16);
        else
            out[0] = out[1] = out[2] = out[3] = 0.0f;
    };
    auto colour_ok = [](const float c[4]) {
        return c[0] >= 0.0f && c[1] >= 0.0f && c[2] >= 0.0f && c[0] <= 16.0f && c[1] <= 16.0f && c[2] <= 16.0f &&
               c[0] + c[1] + c[2] > 0.0f;
    };
    auto unit = [](const float d[4]) {
        const float l = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
        return l > 0.81f && l < 1.21f;
    };
    std::vector<Video::SceneLight> found;
    // Object space to world: clip_to_world * object_to_clip (the draw's rows), an affine 3x4.
    double object_to_world[12] = {};
    bool object_space = false;
    auto to_world = [&](const float in[3], float out[3], bool position) {
        for (int r = 0; r < 3; r++)
            out[r] = object_space ? float(object_to_world[r * 4] * in[0] + object_to_world[r * 4 + 1] * in[1] +
                                          object_to_world[r * 4 + 2] * in[2] + (position ? object_to_world[r * 4 + 3] : 0.0))
                                  : in[r];
    };
    auto directional = [&](const float d[4], const float c[4], bool to_light) {
        Video::SceneLight l;
        l.type = Video::SceneLight::Type::Directional;
        float w[3];
        to_world(d, w, false);
        const float len = std::sqrt(w[0] * w[0] + w[1] * w[1] + w[2] * w[2]);
        for (int i = 0; i < 3; i++)
            l.direction[i] = (to_light ? -w[i] : w[i]) / len, l.colour[i] = c[i];
        found.push_back(l);
    };
    auto point = [&](const float p[4], const float c[4], float radius) {
        Video::SceneLight l;
        l.type = Video::SceneLight::Type::Point;
        to_world(p, l.position, true);
        for (int i = 0; i < 3; i++)
            l.colour[i] = c[i];
        l.inv_radius = radius > 0.0f ? 1.0f / radius : 0.0f;
        found.push_back(l);
    };
    for (const Video::LightRegisterLayout& layout : layouts)
    {
        found.clear();
        const bool sun_layout = layout.kind == Video::LightRegisterLayout::Kind::Sun;
        if (sun_layout)
        {
            if (vs.reads_sun < 0)
            {
                const auto reads = [&](uint32_t n) {
                    return vs.translation.hlsl.find("C(" + std::to_string(n) + ")") != std::string::npos;
                };
                vs.reads_sun = reads(layout.sun_direction) && reads(layout.sun_colour) && reads(layout.ambient_register);
            }
            if (vs.reads_sun == 0)
                continue;
        }
        object_space = sun_layout || layout.object_to_clip_base != 0;
        if (object_space)
        {
            if (!m_register_clip_ok)
                continue;
            float m[16];
            for (uint32_t r = 0; r < 4; r++)
                reg(layout.object_to_clip_base + r, &m[r * 4]);
            double full[16] = {};
            for (int r = 0; r < 4; r++)
                for (int c = 0; c < 4; c++)
                    for (int k = 0; k < 4; k++)
                        full[r * 4 + c] += m_register_clip_to_world[r * 4 + k] * double(m[k * 4 + c]);
            // Affine (bottom row 0 0 0 1) if the draw is in the scene camera's space; else
            // (reflections, shadow passes, the 2D overlay) its lights are not taken.
            const double s = full[15];
            if (std::fabs(s) < 1e-9 || std::fabs(full[12] / s) + std::fabs(full[13] / s) + std::fabs(full[14] / s) > 1e-3)
                continue;
            for (int i = 0; i < 12; i++)
                object_to_world[i] = full[i] / s;
        }
        bool ok = true;
        float a[4], b[4];
        if (sun_layout)
        {
            reg(layout.sun_direction, a), reg(layout.sun_colour, b);
            const float length = std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
            ok = length > 0.01f && colour_ok(b); // not of unit length on a scaled object
            if (ok)
                directional(a, b, layout.direction_to_light);
            for (uint32_t i = 0; i < layout.lamp_count && ok; i++)
            {
                reg(layout.lamp_flags + i, a);
                if (a[0] == 0.0f)
                    continue;
                // Columns: position, -, colour, falloff. The light is colour / (falloff + 2 d^2).
                float m[4][4];
                for (uint32_t r = 0; r < 4; r++)
                    reg(layout.lamp_base + 4 * i + r, m[r]);
                const float position[4] = {m[0][0], m[1][0], m[2][0], 1.0f}, colour[4] = {m[0][2], m[1][2], m[2][2], 0.0f};
                if (!colour_ok(colour))
                    continue;
                // Its reach: where it is down to a hundredth.
                const float brightest = std::max({colour[0], colour[1], colour[2]});
                point(position, colour, std::sqrt(std::max(brightest * 100.0f - m[3][2], 2.0f) * 0.5f));
            }
        }
        else if (layout.kind == Video::LightRegisterLayout::Kind::Counted)
        {
            float n[4];
            reg(layout.count_register, n);
            const uint32_t counts[2] = {uint32_t(n[0]), uint32_t(n[1])};
            if (n[0] != float(counts[0]) || n[1] != float(counts[1]) || n[0] < 0.0f || n[1] < 0.0f || n[2] < 0.0f || n[3] != 0.0f ||
                n[2] != std::floor(n[2]) || counts[0] > layout.directional_max || counts[1] > layout.point_max || n[0] + n[1] == 0.0f)
                continue;
            for (uint32_t i = 0; i < counts[0] && ok; i++)
            {
                reg(layout.directional_base + 2 * i, a), reg(layout.directional_base + 2 * i + 1, b);
                ok = unit(a) && a[3] == 0.0f && colour_ok(b);
                if (ok)
                    directional(a, b, layout.direction_to_light);
            }
            for (uint32_t i = 0; i < counts[1] && ok; i++)
            {
                reg(layout.point_base + 3 * i, a), reg(layout.point_base + 3 * i + 1, b);
                ok = a[3] == 1.0f && colour_ok(b);
                if (ok)
                    point(a, b, layout.point_radius);
            }
        }
        else
        {
            for (uint32_t i = 0; i < layout.slot_count && ok; i++)
            {
                reg(layout.slot_base + 3 * i, b), reg(layout.slot_base + 3 * i + 1, a);
                if ((b[0] == 0.0f && b[1] == 0.0f && b[2] == 0.0f) || (a[3] == 1.0f && layout.point_radius <= 0.0f))
                    continue; // unused slot, or a point light where the layout takes none
                ok = colour_ok(b) && ((a[3] == 0.0f && unit(a)) || a[3] == 1.0f);
                if (ok && a[3] == 0.0f)
                    directional(a, b, layout.direction_to_light);
                else if (ok)
                    point(a, b, layout.point_radius);
            }
        }
        if (!ok || found.empty())
            continue;
        // The sun's share of this draw's light: its first directional light against all its
        // lights and the ambient (luminance), where the layout has the ambient.
        if (layout.ambient_register != 0 && found[0].type == Video::SceneLight::Type::Directional)
        {
            float amb[4];
            reg(layout.ambient_register, amb);
            for (int i = 0; sun_layout && i < 3; i++)
                amb[i] *= amb[3] * layout.ambient_shade;
            auto lum = [](const float c[3]) { return 0.2126 * c[0] + 0.7152 * c[1] + 0.0722 * c[2]; };
            if (amb[0] >= 0.0f && amb[1] >= 0.0f && amb[2] >= 0.0f && amb[0] <= 16.0f && amb[1] <= 16.0f && amb[2] <= 16.0f)
            {
                for (int i = 0; i < 3; i++)
                {
                    const float sun = found[0].colour[i];
                    m_sun_share_rgb_sum[i] += sun + amb[i] > 0.0f ? sun / (sun + amb[i]) : 0.0f;
                }
                double all = lum(amb);
                for (const Video::SceneLight& l : found)
                    all += lum(l.colour);
                if (all > 0.0)
                    m_sun_share_sum += lum(found[0].colour) / all, m_sun_share_count++;
            }
        }
        // Merged by place: the same light reaches several shaders (in Sneak King the sun is in
        // the engine's vertex-lit shader at half the level shader's colour): the brightest stays.
        for (const Video::SceneLight& l : found)
        {
            Video::SceneLight* same = nullptr;
            for (size_t k = 0; k < m_register_lights.size(); k++)
            {
                Video::SceneLight& e = m_register_lights[k];
                if (e.type != l.type)
                    continue;
                const bool match = l.type == Video::SceneLight::Type::Directional
                                       ? e.direction[0] * l.direction[0] + e.direction[1] * l.direction[1] + e.direction[2] * l.direction[2] > 0.9995f
                                       : std::fabs(e.position[0] - l.position[0]) + std::fabs(e.position[1] - l.position[1]) +
                                                 std::fabs(e.position[2] - l.position[2]) < 1.0f;
                if (match)
                {
                    same = &e;
                    m_register_light_draws[k]++;
                    break;
                }
            }
            if (same == nullptr)
            {
                if (m_register_lights.size() < Video::kMaxSceneLights)
                    m_register_lights.push_back(l), m_register_light_draws.push_back(1),
                        m_register_light_object.push_back(object_space && l.type == Video::SceneLight::Type::Directional ? 1 : 0);
            }
            else if (l.colour[0] + l.colour[1] + l.colour[2] > same->colour[0] + same->colour[1] + same->colour[2])
                memcpy(same->colour, l.colour, sizeof(l.colour));
        }
        return; // one layout per draw
    }
}

void CommandProcessor::FlushRegisterLights(uint64_t frame)
{
    if (m_register_lights_frame != frame)
        return;
    // An object-space light few of the frame's lit draws had is left out: draws in another
    // camera's space (Pocketbike Racer: objects drawn through a camera other than the frame's)
    // give the frame's lights turned. Kept: those at least a tenth of the most-seen one's
    // draws. World-space lights are all kept (a point light reaches only the draws near it).
    uint32_t most = 0;
    for (size_t i = 0; i < m_register_lights.size(); i++)
        if (m_register_light_object[i] != 0)
            most = std::max(most, m_register_light_draws[i]);
    for (size_t i = 0; i < m_register_lights.size(); i++)
        if (m_register_light_object[i] == 0 || m_register_light_draws[i] * 10 >= most)
            Video::AddSceneLight(frame, m_register_lights[i]);
    m_register_lights.clear();
    m_register_light_draws.clear();
    m_register_light_object.clear();
    if (m_sun_share_count != 0)
    {
        // Smoothed over frames (Big Bumpin's frames have few draws with the ambient, and their
        // mean jumped between 25% and 96%), at most 80%: some light is always left in shadow.
        const float now = std::min(float(m_sun_share_sum / m_sun_share_count), 0.8f);
        for (int i = 0; i < 3; i++)
        {
            const float c = std::min(float(m_sun_share_rgb_sum[i] / m_sun_share_count), 0.8f);
            m_sun_share_rgb[i] = m_sun_share > 0.0f ? m_sun_share_rgb[i] + (c - m_sun_share_rgb[i]) * 0.02f : c;
        }
        m_sun_share = m_sun_share > 0.0f ? m_sun_share + (now - m_sun_share) * 0.02f : now;
        if (frame >= m_sun_share_logged + 600)
        {
            m_sun_share_logged = frame;
            LOG_GPU(INFO, "Scene lights: frame %llu, the sun is %.0f%% of lit draws' light (%u draws with an ambient term)",
                    static_cast<unsigned long long>(frame), 100.0 * m_sun_share, m_sun_share_count);
        }
    }
}

// A stacked 2D texture (fetch constant dword 1 bit 10; its slices less one in dword 2 bits 26-31)
// that resolves wrote: the title's colour grading table, 16 slices of 16x16 at 0x0B818000, sampled by
// PS F1BC9087036E3750 with three coordinates. Its slices are laid side by side in a 2D texture, which
// tfetch3D (xenos_shader_common.h) blends between: the index has bit 25 set and the slices less one in
// bits 19-24.
// Whether the red, green and blue that texture fetch constant `n` returns are gamma encoded (UE3's sRGB
// textures: most of this title's colour textures, and its Scaleform images).
bool CommandProcessor::TextureGamma(uint32_t n)
{
    const uint32_t d0 = R(Reg::FETCH_CONSTANTS + 6 * n), swizzle = R(Reg::FETCH_CONSTANTS + 6 * n + 3) >> 1;
    uint32_t gamma = 0, plain = 0;
    for (uint32_t i = 0; i < 3; i++)
        if (const uint32_t s = (swizzle >> (3 * i)) & 7; s < 4)
            (((d0 >> (2 + 2 * s)) & 3) == 3 ? gamma : plain)++;
    if (gamma != 0 && plain != 0)
        LogOnce("Texture with only some of its colours gamma encoded (fetch constant %08X, swizzle %03X): all decoded", d0, swizzle & 0xFFF);
    return gamma != 0;
}

uint32_t CommandProcessor::BindStack(uint32_t n)
{
    uint32_t d[6];
    for (uint32_t k = 0; k < 6; k++)
        d[k] = R(Reg::FETCH_CONSTANTS + 6 * n + k);
    const uint32_t base = d[1] & 0x1FFFF000, slices = (d[2] >> 26) + 1;
    const uint32_t width = (d[2] & 0x1FFF) + 1, height = ((d[2] >> 13) & 0x1FFF) + 1;
    const auto it = m_resolved.find(base);
    if (it == m_resolved.end() || it->second.stack == nullptr)
    {
        LogOnce("Stacked texture 0x%08X (%ux%u, %u slices) is not a resolve: not supported yet as 3D (sampled as black)", base, width, height, slices);
        return 0;
    }
    ResolvedTexture& rt = it->second;
    if ((d[4] & 3) != 3)
        LogOnce("Stacked texture 0x%08X: point filtering between slices is not supported yet (blended)", base);
    if (width > rt.width || height > rt.height)
    {
        LogOnce("Stacked texture 0x%08X is fetched larger (%ux%u) than its resolve (%ux%u)", base, width, height, rt.width, rt.height);
        return 0;
    }
    if (rt.stack_fetch == nullptr || rt.stack_fetch->Width() != width * slices || rt.stack_fetch->Height() != height)
    {
        Rhi::TextureDesc td;
        td.width = width * slices;
        td.height = height;
        td.format = rt.stack->GetFormat();
        td.render_target = true;
        td.name = "resolved stack (side by side)";
        rt.stack_fetch = m_device->CreateTexture(td);
        rt.stack_resolves = ~0ull;
        if (rt.stack_fetch == nullptr)
            return 0;
        LOG_GPU(INFO, "Stacked texture 0x%08X: %u slices of %ux%u", base, slices, width, height);
    }
    if (rt.stack_resolves != rt.resolves)
    {
        for (uint32_t s = 0; s < slices; s++)
            m_device->CopyTexture(*rt.stack_fetch, s * width, 0, *rt.stack, s * rt.width, 0, width, height);
        rt.stack_resolves = rt.resolves;
    }
    Rhi::Swizzle swizzle;
    for (uint32_t i = 0; i < 4; i++)
    {
        const uint32_t s = (d[3] >> (1 + 3 * i)) & 7;
        swizzle.c[i] = s < 4 ? uint8_t(rt.swap_rb && s != 1 && s != 3 ? 2 - s : s) : s == 5 ? 5 : 4;
    }
    return m_device->TextureIndex(*rt.stack_fetch, swizzle) | (slices - 1) << 19 | 1u << 25;
}

uint32_t CommandProcessor::BindTexture(uint32_t n, uint32_t& sampler, uint32_t& kind)
{
    uint32_t d[6];
    for (uint32_t k = 0; k < 6; k++)
        d[k] = R(Reg::FETCH_CONSTANTS + 6 * n + k);
    sampler = 0;
    // xenos.h DataDimension (dword 5 bits 9-10): 0 1D, 1 2D/stacked, 2 3D, 3 cube.
    const uint32_t dimension = (d[5] >> 9) & 3;
    kind = dimension == 2 ? 1 : dimension == 3 ? 2 : 0;
    if ((d[0] & 3) != 2) // xenos.h FetchConstantType::kTexture
    {
        LogOnce("Texture fetch constant %u is not a texture fetch constant (%08X)", n, d[0]);
        return 0;
    }
    if (dimension == 0)
    {
        LogOnce("1D textures are not supported yet (fetch constant %08X %08X)", d[0], d[1]);
        return 0;
    }
    // Each component's sign (xenos.h TextureSign, dword 0 bits 2-9): 0 unsigned, 1 signed, 2 unsigned
    // biased, 3 gamma, which the shader undoes (TextureGamma). Float formats are signed anyway.
    if (const uint32_t signs = (d[0] >> 2) & 0xFF, f = d[1] & 0x3F; signs != 0 && !TextureGamma(n) && !((f >= 27 && f <= 32) || (f >= 36 && f <= 38)))
        LogOnce("Texture component signs %02X (fetch constant %08X, format %u) are sampled as unsigned", signs, d[0], f);

    Rhi::SamplerDesc sd;
    auto filter = [](uint32_t f) { return f == 0 ? Rhi::Filter::Point : Rhi::Filter::Linear; };
    sd.mag = filter((d[3] >> 19) & 3);
    sd.min = filter((d[3] >> 21) & 3);
    // The filter between mip levels (xenos.h TextureFilter, bits 23-24): 0 the nearest one, 1 both
    // blended, 2 the largest level only.
    const uint32_t mip_filter = (d[3] >> 23) & 3;
    sd.mip = filter(mip_filter);
    sd.u = AddressMode((d[0] >> 10) & 7);
    sd.v = AddressMode((d[0] >> 13) & 7);
    sd.w = AddressMode((d[0] >> 16) & 7);

    const uint32_t format = d[1] & 0x3F, endian = (d[1] >> 6) & 3, base = d[1] & 0xFFFFF000;
    // Size (xenos.h xe_gpu_texture_fetch_t dword 2): 2D and cube 13/13 bits (cube: 6 faces),
    // 3D 11/11/10 bits; each field holds size - 1. Stacked 2D textures use their first slice.
    const bool volume = dimension == 2;
    const uint32_t width = volume ? (d[2] & 0x7FF) + 1 : (d[2] & 0x1FFF) + 1;
    const uint32_t height = volume ? ((d[2] >> 11) & 0x7FF) + 1 : ((d[2] >> 13) & 0x1FFF) + 1;
    const uint32_t slices = volume ? ((d[2] >> 22) & 0x3FF) + 1 : dimension == 3 ? 6 : 1;
    const uint32_t pitch = ((d[0] >> 22) & 0x1FF) * 32;
    const bool tiled = (d[0] >> 31) != 0;
    // Mip levels below the first (dword 5: their address, bit 11 whether the small ones share a
    // tile; dword 4 bits 6-9: the last level, 12-21 the title's bias in 32nds).
    const uint32_t mip_base = d[5] & 0xFFFFF000;
    const uint32_t log2_w = std::bit_width(width - 1), log2_h = std::bit_width(height - 1); // rounded up
    uint32_t levels = 1;
    if (!volume && mip_filter != 2 && mip_base != 0)
        levels += std::min((d[4] >> 6) & 0xF, uint32_t(std::bit_width(std::max(width, height))) - 1);
    if (((d[4] >> 2) & 0xF) != 0)
        LogOnce("A texture's first mip levels are skipped (fetch constant dword 4 %08X): not supported, all are used", d[4]);
    if (levels > 1)
    {
        sd.mip_bias = float(int32_t(d[4] << 10) >> 22) / 32.0f + m_mip_bias;
        if (sd.min == Rhi::Filter::Linear && sd.mag == Rhi::Filter::Linear)
            sd.anisotropy = uint8_t(Port::Config::Get().anisotropy);
    }
    sampler = m_device->SamplerIndex(sd);

    // Components before the swizzle: single- and two-component formats replicate their last
    // component into the rest (xenos.h TextureFormat notes); then the fetch constant swizzle
    // (dword 3 bits 1-12: 0-3 component, 4 zero, 5 one).
    // Blocks: one texel, or 4x4 texels for the DXT formats (stored as BCn after the endian
    // swap, as Xenia's texture_util does).
    uint32_t log2_bpp = 0, block = 1;
    Rhi::Format host_format = Rhi::Format::Unknown;
    uint8_t components[4] = {0, 1, 2, 3};
    // k_24_8 (22) of a depth resolve: its R32_FLOAT copy, depth in every component (Xenia loads
    // k_24_8 as unorm depth in the red channel). Condemned 2 samples its scene depth this way.
    if ((format == 22 || format == 23) && kind == 0) // k_24_8, k_24_8_FLOAT
    {
        const auto resolved = m_resolved.find(base & 0x1FFFFFFF);
        if (resolved != m_resolved.end() && resolved->second.depth != nullptr)
        {
            Rhi::Swizzle swizzle;
            for (uint32_t i = 0; i < 4; i++)
            {
                const uint32_t s = (d[3] >> (1 + 3 * i)) & 7;
                swizzle.c[i] = s < 4 ? 0 : s == 5 ? 5 : 4;
            }
            return m_device->TextureIndex(*resolved->second.depth, swizzle);
        }
        LogOnce("k_24_8%s texture at 0x%08X is not a depth resolve: not supported yet (sampled as black)", format == 23 ? "_FLOAT" : "",
                base);
        return 0;
    }
    switch (format)
    {
    case 2: host_format = Rhi::Format::R8_UNORM, log2_bpp = 0, components[1] = components[2] = components[3] = 0; break;
    case 10: host_format = Rhi::Format::R8G8_UNORM, log2_bpp = 1, components[2] = components[3] = 1; break;
    case 6: host_format = Rhi::Format::R8G8B8A8_UNORM, log2_bpp = 2; break;
    case 18: host_format = Rhi::Format::BC1_UNORM, log2_bpp = 3, block = 4; break; // k_DXT1
    case 19: host_format = Rhi::Format::BC2_UNORM, log2_bpp = 4, block = 4; break; // k_DXT2_3
    case 20: host_format = Rhi::Format::BC3_UNORM, log2_bpp = 4, block = 4; break; // k_DXT4_5
    case 49: host_format = Rhi::Format::BC5_UNORM, log2_bpp = 4, block = 4; break; // k_DXN (Xenia: BC5)
    // The rest as Xenia's D3D12 texture cache (d3d12_texture_cache.cc host_formats_): the
    // _EXPAND formats are loaded as half floats; the first component is in the low bits.
    case 7: case 54: host_format = Rhi::Format::R10G10B10A2_UNORM, log2_bpp = 2; break; // k_2_10_10_10, _AS_16_16_16_16
    case 24: host_format = Rhi::Format::R16_UNORM, log2_bpp = 1, components[1] = components[2] = components[3] = 0; break; // k_16
    case 26: host_format = Rhi::Format::R16G16B16A16_UNORM, log2_bpp = 3; break;     // k_16_16_16_16
    case 27: case 30: host_format = Rhi::Format::R16_FLOAT, log2_bpp = 1, components[1] = components[2] = components[3] = 0; break; // k_16_EXPAND, k_16_FLOAT
    case 28: case 31: host_format = Rhi::Format::R16G16_FLOAT, log2_bpp = 2, components[2] = components[3] = 1; break; // k_16_16_EXPAND, k_16_16_FLOAT
    case 29: case 32: host_format = Rhi::Format::R16G16B16A16_FLOAT, log2_bpp = 3; break; // k_16_16_16_16_EXPAND, k_16_16_16_16_FLOAT
    case 36: host_format = Rhi::Format::R32_FLOAT, log2_bpp = 2, components[1] = components[2] = components[3] = 0; break; // k_32_FLOAT
    case 37: host_format = Rhi::Format::R32G32_FLOAT, log2_bpp = 3, components[2] = components[3] = 1; break; // k_32_32_FLOAT
    case 38: host_format = Rhi::Format::R32G32B32A32_FLOAT, log2_bpp = 4; break;     // k_32_32_32_32_FLOAT
    case 50: host_format = Rhi::Format::R8G8B8A8_UNORM, log2_bpp = 2; break;         // k_8_8_8_8_AS_16_16_16_16
    // 16-bit packed colours, expanded to 8_8_8_8 on upload (ExpandPacked16): the host formats
    // with these layouts are optional on Vulkan, and Xenia swaps red and blue for them anyway.
    case 3: // k_1_5_5_5
    case 4: // k_5_6_5 (no alpha: the last component, blue, is replicated, as Xenia's RGBB)
    case 15: // k_4_4_4_4
        host_format = Rhi::Format::R8G8B8A8_UNORM, log2_bpp = 1;
        if (format == 4)
            components[3] = 2;
        break;
    default:
        LogOnce("Texture format %u is not supported yet (sampled as black)", format);
        return 0;
    }

    // A texture that a resolve wrote holds the render target's colours; a resolve with the
    // red/blue swap stored them swapped in memory.
    // Resolves keep 8_8_8_8 or 16-bit float copies, whatever the destination (Resolve): a fetch
    // of the resolved address in any of those formats samples that copy. (27, 28 and 29 are 30, 31 and
    // 32 as textures that can be filtered: this title's water reads the steepness of its fine ripples,
    // resolved to 0x0E220000 with 0000EF82, as 28.)
    const bool resolved_format = format == 6 || format == 7 || format == 26 || format == 27 || format == 28 || format == 29 || format == 32 ||
                                 format == 50 || format == 54 || format == 24 || format == 30 || format == 31 || format == 36;
    const auto resolved = m_resolved.find(base & 0x1FFFFFFF);
    if (resolved != m_resolved.end() && resolved_format && kind == 0)
    {
        if (resolved->second.swap_rb)
            std::swap(components[0], components[2]);
    }
    Rhi::Swizzle swizzle;
    for (uint32_t i = 0; i < 4; i++)
    {
        const uint32_t s = (d[3] >> (1 + 3 * i)) & 7;
        swizzle.c[i] = s < 4 ? components[s] : s == 5 ? 5 : 4;
    }
    if (resolved != m_resolved.end() && resolved_format && kind == 0)
    {
        ResolvedTexture& rt = resolved->second;
        if (width >= rt.width && height >= rt.height)
            return m_device->TextureIndex(*rt.texture, swizzle);
        const uint32_t w = uint32_t(uint64_t(std::min(width, rt.width)) * rt.texture->Width() / rt.width);
        const uint32_t h = uint32_t(uint64_t(std::min(height, rt.height)) * rt.texture->Height() / rt.height);
        if (rt.fetch == nullptr || rt.fetch->Width() != w || rt.fetch->Height() != h || rt.fetch->GetFormat() != rt.texture->GetFormat())
        {
            Rhi::TextureDesc td;
            td.width = w;
            td.height = h;
            td.format = rt.texture->GetFormat();
            td.render_target = true;
            td.name = "resolved texture (fetch size)";
            rt.fetch = m_device->CreateTexture(td);
            rt.fetch_resolves = ~0ull;
            if (rt.fetch == nullptr)
                return m_device->TextureIndex(*rt.texture, swizzle);
            LogOnce("Resolved texture 0x%08X (%ux%u) fetched as %ux%u: sampled through a copy of that rect", base,
                    rt.texture->Width(), rt.texture->Height(), w, h);
        }
        if (rt.fetch_resolves != rt.resolves)
        {
            m_device->CopyTexture(*rt.fetch, 0, 0, *rt.texture, 0, 0, w, h);
            rt.fetch_resolves = rt.resolves;
        }
        return m_device->TextureIndex(*rt.fetch, swizzle);
    }
    if (volume && tiled)
    {
        LogOnce("Tiled 3D textures are not supported yet (fetch constant %08X %08X)", d[0], d[1]);
        return 0;
    }

    const uint32_t blocks_w = (width + block - 1) / block, blocks_h = (height + block - 1) / block;
    if (block > 1 && ((width | height) & 3) != 0)
        LogOnce("DXT texture %ux%u is not a whole number of blocks: stored padded to %ux%u", width, height, blocks_w * 4,
                blocks_h * 4);
    GuestTexture& gt = m_guest_textures[{base, d[0], d[1], d[2], levels > 1 ? mip_base | levels : 0}];
    // The texture as the guest describes it, or (material overrides) its replacement's.
    auto create = [&](const MaterialOverrides::Image* image) {
        Rhi::TextureDesc td;
        td.width = image != nullptr ? image->width : blocks_w * block;
        td.height = image != nullptr ? image->height : blocks_h * block;
        td.format = image != nullptr ? image->format : host_format;
        td.kind = volume ? Rhi::TextureKind::Texture3D : dimension == 3 ? Rhi::TextureKind::Cube : Rhi::TextureKind::Texture2D;
        td.depth = volume ? slices : 1;
        td.mips = image != nullptr ? 1 : levels;
        td.name = image != nullptr ? "guest texture (replaced)" : "guest texture";
        gt.texture = m_device->CreateTexture(td);
        gt.replacement = image;
        return gt.texture != nullptr;
    };
    if (gt.texture == nullptr && !create(nullptr))
        return 0;
    // The bindless index, noting the material of a texture an override gave one.
    auto bound = [&]() {
        const uint32_t index = m_device->TextureIndex(*gt.texture, swizzle);
        if (gt.material.custom)
            m_texture_materials[index] = gt.material;
        else if (!m_texture_materials.empty())
            m_texture_materials.erase(index);
        if (gt.opaque)
            m_opaque_textures.insert(index);
        else if (!m_opaque_textures.empty())
            m_opaque_textures.erase(index);
        return index;
    };
    // Checked once per frame: re-uploaded only when the guest bytes' hash changes.
    if (gt.checked_frame != m_frames)
    {
        gt.checked_frame = m_frames;
        // A replacement that was still being read when the texture was uploaded: uploaded
        // again once it is ready.
        if (gt.waiting && m_materials.Poll(gt.identity))
            gt.waiting = false, gt.uploaded = false;
        const uint32_t bpp = 1u << log2_bpp, pitch_blocks = pitch / block;
        const uint32_t pitch_aligned = (std::max(pitch_blocks, blocks_w) + 31) & ~31u;
        // Slices (Xenia texture_util GetGuestTextureLayout): rows of pitch (tiled: aligned to
        // 32 blocks) times the height aligned to 32 texels; a 3D texture's depth slices follow
        // each other at that stride, cube faces at that stride aligned to 4 KB.
        const uint32_t row_bytes = (tiled ? pitch_aligned : pitch_blocks) * bpp;
        uint32_t slice_rows = ((height + 31) & ~31u) / block;
        if (tiled)
            slice_rows = (slice_rows + 31) & ~31u;
        const uint32_t slice_stride = volume ? row_bytes * slice_rows : (row_bytes * slice_rows + 4095) & ~4095u;
        // Levels no wider or no higher than 16 texels share one tile (Xenia texture_util
        // GetPackedMipLevel, GetPackedMipOffset): the level that starts it, and where in it a
        // level's first block is.
        const uint32_t log2_size = std::min(log2_w, log2_h);
        const uint32_t tail = ((d[5] >> 11) & 1) == 0 || volume ? ~0u : log2_size > 4 ? log2_size - 4 : 0;
        const auto place = [&](uint32_t level, uint32_t& x, uint32_t& y) {
            x = y = 0;
            if (level < tail)
                return;
            const uint32_t n = level - tail;
            const bool wide = log2_w > log2_h;
            if (n < 3)
                (wide ? y : x) = (16u >> n) / block;
            else
                (wide ? x : y) = ((1u << ((wide ? log2_w : log2_h) - tail)) >> (n - 2)) / block;
        };
        uint32_t base_x = 0, base_y = 0;
        place(0, base_x, base_y);
        const uint32_t extent = tiled ? pitch_aligned * ((base_y + blocks_h + 31) & ~31u) * bpp
                                      : (pitch_blocks * (base_y + blocks_h - 1) + base_x + blocks_w) * bpp;
        const uint8_t* src = PhysicalRange(base, slice_stride * (slices - 1) + extent);
        if (src == nullptr)
        {
            LogOnce("Texture at 0x%08X (%ux%ux%u, format %u) is not in allocated physical memory", base, width, height, slices, format);
            return 0;
        }
        const size_t bytes = size_t(slice_stride) * (slices - 1) + extent;
        // The levels below the first, one after the other at mip_base, each as large as a power of two
        // texture's would be, in whole tiles (tiled) or rows of 256 bytes, its slices 4 KB aligned.
        struct Level
        {
            uint32_t offset = 0, pitch = 0, stride = 0; // bytes, blocks, bytes from slice to slice
        };
        Level level_at[16];
        uint32_t mip_bytes = 0;
        for (uint32_t l = 1; l < levels && l <= tail; l++)
        {
            const uint32_t w = (std::max(1u, (1u << log2_w) >> l) + block - 1) / block, h = (std::max(1u, (1u << log2_h) >> l) + block - 1) / block;
            level_at[l].offset = mip_bytes;
            level_at[l].pitch = tiled ? (w + 31) & ~31u : ((w * bpp + 255) & ~255u) / bpp;
            level_at[l].stride = (level_at[l].pitch * ((h + 31) & ~31u) * bpp + 4095) & ~4095u;
            mip_bytes += level_at[l].stride * slices;
        }
        const uint8_t* mip_src = mip_bytes != 0 ? PhysicalRange(mip_base, mip_bytes) : nullptr;
        if (mip_bytes != 0 && mip_src == nullptr)
        {
            LogOnce("The mip levels of a texture, at 0x%08X, are not in allocated physical memory", mip_base);
            return 0;
        }
        const uint64_t sampled = SampledHash(src, bytes) ^ (mip_src != nullptr ? SampledHash(mip_src, mip_bytes) * 3 : 0);
        if (gt.uploaded && !gt.dynamic && sampled == gt.sampled && m_check_clock < gt.full_frame + kFullCheckFrames)
            return bound();
        const uint64_t hash = GuestHash(src, bytes) ^ (mip_src != nullptr ? GuestHash(mip_src, mip_bytes) * 3 : 0);
        gt.full_frame = m_check_clock;
        gt.sampled = sampled;
        if (gt.uploaded && hash == gt.hash)
            return bound();
        if (!gt.uploaded)
        {
            const uint64_t spread = (base >> 12) % kFullCheckFrames; // spread the full checks over frames
            gt.full_frame = m_check_clock >= spread ? m_check_clock - spread : 0;
        }
        gt.dynamic |= gt.uploaded;
        gt.hash = hash;
        gt.uploaded = true;
        m_frame.texture_uploads++;
        struct Timed // the load's time, however it ends (the "Long frame" log line)
        {
            ShaderWork& work;
            std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
            ~Timed() { work.texture_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(); }
        } timed{m_work_frame};
        m_work_frame.texture_mb += double(bytes + mip_bytes) / 1048576;
        const uint32_t x_or = EndianXor(endian);
        std::vector<uint8_t> texels;
        // One level of one slice, `w` x `h` blocks from (x0, y0) on: into texels, endian swapped.
        const auto read = [&](const uint8_t* slice, uint32_t row, uint32_t x0, uint32_t y0, uint32_t w, uint32_t h) {
            texels.resize(size_t(w) * h * bpp);
            // Blocks of whole words: gathered as they are, then swapped in one vectorised pass.
            if (bpp >= 4)
            {
                std::vector<uint8_t>& raw = m_chunk_bytes;
                raw.resize(texels.size());
                const auto gather = [&]<uint32_t N>() {
                    uint8_t* out = raw.data();
                    for (uint32_t y = y0; y < y0 + h; y++)
                        for (uint32_t x = x0; x < x0 + w; x++, out += N)
                            memcpy(out, slice + (tiled ? uint32_t(Tiled2D(int32_t(x), int32_t(y), row, log2_bpp)) : (y * row + x) * N), N);
                };
                bpp == 4 ? gather.template operator()<4>() : bpp == 8 ? gather.template operator()<8>() : gather.template operator()<16>();
                CopySwapped(texels.data(), raw.data(), uint32_t(raw.size()), endian);
                return;
            }
            for (uint32_t y = 0; y < h; y++)
                for (uint32_t x = 0; x < w; x++)
                {
                    const uint32_t offset =
                        tiled ? uint32_t(Tiled2D(int32_t(x0 + x), int32_t(y0 + y), row, log2_bpp)) : ((y0 + y) * row + x0 + x) * bpp;
                    for (uint32_t b = 0; b < bpp; b++)
                        texels[(size_t(y) * w + x) * bpp + b] = slice[(offset + b) ^ x_or];
                }
        };
        const bool packed16 = format == 3 || format == 4 || format == 15; // expanded to host_format after the read
        for (uint32_t z = 0; z < slices; z++)
        {
            read(src + size_t(z) * slice_stride, tiled ? pitch_aligned : pitch_blocks, base_x, base_y, blocks_w, blocks_h);
            // Material overrides (2D textures): the top level's identity names its replacement
            // and material; --dump-textures writes it out (not a texture that keeps changing).
            const MaterialOverrides::Image* image = nullptr;
            gt.material = {};
            if (z == 0)
                gt.opaque = m_observer != nullptr && dimension == 1 && OpaqueTexels(host_format, format, texels);
            if (z == 0 && dimension == 1 && m_materials.Active() && !packed16)
            {
                const uint64_t identity = MaterialOverrides::Identity(host_format, blocks_w * block, blocks_h * block, texels.data(), texels.size());
                if (!gt.dynamic)
                    m_materials.Dump(identity, host_format, blocks_w * block, blocks_h * block, texels.data(), texels.size());
                if (m_materials_on)
                {
                    const MaterialOverrides::Entry& e = m_materials.Find(identity);
                    image = e.replacement.get();
                    gt.material = e.material;
                    gt.identity = identity;
                    gt.waiting = e.pending;
                }
            }
            // The button prompts: the version for the set that is shown (a mod's replacement wins).
            if (z == 0 && dimension == 1 && image == nullptr && host_format == Rhi::Format::BC3_UNORM && blocks_w == 16 && blocks_h == 16)
            {
                ButtonGlyphs::Kind kind;
                gt.glyph = ButtonGlyphs::Match(MaterialOverrides::Identity(host_format, 64, 64, texels.data(), texels.size()), kind);
                if (gt.glyph)
                    image = m_glyphs.Get(ButtonGlyphs::Set(m_prompt_set), kind);
            }
            if (z == 0 && image != gt.replacement && !create(image))
                return 0;
            if (image != nullptr)
            {
                m_device->UploadTexture(*gt.texture, image->data.data(), image->row_pitch, 0);
                break; // a 2D texture's replacement: its one slice
            }
            for (uint32_t l = 0; l < levels; l++)
            {
                const uint32_t w = (std::max(1u, (blocks_w * block) >> l) + block - 1) / block;
                if (l > 0)
                {
                    const uint32_t h = (std::max(1u, (blocks_h * block) >> l) + block - 1) / block;
                    const uint32_t stored = std::min(l, tail);
                    uint32_t x = 0, y = 0;
                    place(l, x, y);
                    if (stored == 0) // the whole texture is in the one tile
                        read(src + size_t(z) * slice_stride, tiled ? pitch_aligned : pitch_blocks, x, y, w, h);
                    else
                        read(mip_src + level_at[stored].offset + size_t(z) * level_at[stored].stride, level_at[stored].pitch, x, y, w, h);
                }
                if (packed16)
                    ExpandPacked16(format, texels);
                m_device->UploadTexture(*gt.texture, texels.data(), w * (packed16 ? 4 : bpp), z, l);
            }
        }
    }
    return bound();
}

// 16-bit packed colour texels (little-endian after the endian swap) expanded in place to
// 8_8_8_8, component 0 in the low bits as in Xenia's load shaders: k_1_5_5_5 (3) x 0-4, y 5-9,
// z 10-14, w 15; k_5_6_5 (4) x 0-4, y 5-10, z 11-15, w = 1; k_4_4_4_4 (15) four nibbles.
// True if every texel's alpha is 1: 8_8_8_8 (alpha 255), DXT1 (no block in its
// three-colour-and-transparent mode, or none using that index), DXT2/3 (every nibble 15), DXT4/5
// (both alpha endpoints 255). Other formats: false.
bool CommandProcessor::OpaqueTexels(Rhi::Format host_format, uint32_t format, const std::vector<uint8_t>& texels)
{
    if (texels.empty())
        return false;
    switch (host_format)
    {
    case Rhi::Format::R8G8B8A8_UNORM:
        if (format != 6)
            return false;
        for (size_t i = 3; i < texels.size(); i += 4)
            if (texels[i] != 255)
                return false;
        return true;
    case Rhi::Format::BC1_UNORM:
        for (size_t b = 0; b + 8 <= texels.size(); b += 8)
        {
            const uint32_t c0 = texels[b] | texels[b + 1] << 8, c1 = texels[b + 2] | texels[b + 3] << 8;
            if (c0 > c1)
                continue;
            for (int i = 0; i < 4; i++)
                for (int k = 0; k < 8; k += 2)
                    if (((texels[b + 4 + i] >> k) & 3) == 3)
                        return false;
        }
        return true;
    case Rhi::Format::BC2_UNORM:
        for (size_t b = 0; b + 16 <= texels.size(); b += 16)
            for (int i = 0; i < 8; i++)
                if (texels[b + i] != 0xFF)
                    return false;
        return true;
    case Rhi::Format::BC3_UNORM:
        for (size_t b = 0; b + 16 <= texels.size(); b += 16)
            if (texels[b] != 0xFF || texels[b + 1] != 0xFF)
                return false;
        return true;
    default:
        return false;
    }
}

void CommandProcessor::ExpandPacked16(uint32_t format, std::vector<uint8_t>& texels)
{
    const size_t count = texels.size() / 2;
    std::vector<uint8_t> out(count * 4);
    auto scale = [](uint32_t v, uint32_t bits) { return uint8_t((v * 255u + ((1u << bits) - 1) / 2) / ((1u << bits) - 1)); };
    for (size_t i = 0; i < count; i++)
    {
        const uint32_t v = uint32_t(texels[2 * i]) | uint32_t(texels[2 * i + 1]) << 8;
        uint8_t* o = &out[4 * i];
        switch (format)
        {
        case 3:
            o[0] = scale(v & 0x1F, 5), o[1] = scale((v >> 5) & 0x1F, 5), o[2] = scale((v >> 10) & 0x1F, 5), o[3] = (v >> 15) != 0 ? 255 : 0;
            break;
        case 4:
            o[0] = scale(v & 0x1F, 5), o[1] = scale((v >> 5) & 0x3F, 6), o[2] = scale((v >> 11) & 0x1F, 5), o[3] = 255;
            break;
        default:
            o[0] = scale(v & 0xF, 4), o[1] = scale((v >> 4) & 0xF, 4), o[2] = scale((v >> 8) & 0xF, 4), o[3] = scale((v >> 12) & 0xF, 4);
            break;
        }
    }
    texels = std::move(out);
}

// Small colour resolves are also written to guest memory, as the GPU does: the title's CPU
// reads some of them (the CharacterTool encodes its 256x256 PNG thumbnail from its 512x256
// save-dialog resolve, which stayed black without this). Larger ones (the scene,
// post-processing) are only sampled, so they stay on the GPU.
// The title waits for the resolve with an EVENT_WRITE_SHD fence, which is written as the
// packet is parsed, so a read-back that lands a frame later is too late for a CPU reader
// (round 30: the PNG was encoded between the resolve and the late write). A one-off resolve (its
// destination not resolved in the two frames before) is therefore read at once, waiting for the
// GPU, where the device can do that inside a frame (D3D12; Vulkan since round 65, by splitting
// the frame's submission); resolves repeated every frame, and every resolve on a device that
// cannot, are read back without waiting and written at the next swaps (WriteBackResolves), one
// read per destination in flight.
void CommandProcessor::RequestResolveWriteback(ResolvedTexture& rt, uint32_t base, uint32_t pitch, uint32_t height, uint32_t endian, bool one_off)
{
    if (one_off && m_device->CanReadTextureInFrame())
    {
        std::vector<uint8_t> rgba;
        if (m_device->ReadTexture(*rt.texture, rgba))
        {
            WriteResolve({0, base, pitch, height, endian, rt.swap_rb}, rgba);
            return;
        }
        LogOnce("Resolve writeback: the waiting read of 0x%08X failed; read without waiting", base);
    }
    for (const ResolveWriteback& w : m_writebacks)
        if (w.base == base)
            return; // the read in flight is replaced by the next resolve's
    // The limit is for the larger images (a race resolves the reflection cube's six faces and the
    // glow's steps every frame, which filled it); the little ones are what a CPU reads. This title
    // sets its exposure from a 64x64 one (sub_822234F0) late in the frame, and it was always dropped.
    if (m_writebacks.size() >= kWritebackMaxPending && (pitch > kWritebackAlways || height > kWritebackAlways))
        return;
    const uint64_t ticket = m_device->RequestRead(*rt.texture);
    if (ticket == 0)
    {
        LogOnce("Resolve writeback: this device cannot read textures back (the CPU sees no resolves)");
        return;
    }
    m_writebacks.push_back({ticket, base, pitch, height, endian, rt.swap_rb});
}

// Tiled 8_8_8_8 (Tiled2D), red and blue exchanged when the copy swaps them (as sampled, see the
// resolved-texture fetch), then the destination's endian swap.
void CommandProcessor::WriteResolve(const ResolveWriteback& w, const std::vector<uint8_t>& rgba)
{
    if (rgba.size() < size_t(w.pitch) * w.height * 4)
        return;
    const uint32_t pitch_aligned = (w.pitch + 31) & ~31u;
    const uint32_t extent = pitch_aligned * ((w.height + 31) & ~31u) * 4;
    uint8_t* dst = const_cast<uint8_t*>(PhysicalRange(w.base, extent));
    if (dst == nullptr)
    {
        LogOnce("Resolve writeback: 0x%08X (%ux%u) is not in allocated physical memory", w.base, w.pitch, w.height);
        return;
    }
    const uint32_t x_or = EndianXor(w.endian);
    for (uint32_t y = 0; y < w.height; y++)
        for (uint32_t x = 0; x < w.pitch; x++)
        {
            const uint8_t* t = rgba.data() + (size_t(y) * w.pitch + x) * 4;
            const uint8_t texel[4] = {w.swap_rb ? t[2] : t[0], t[1], w.swap_rb ? t[0] : t[2], t[3]};
            const uint32_t offset = uint32_t(Tiled2D(int32_t(x), int32_t(y), pitch_aligned, 2));
            for (uint32_t b = 0; b < 4; b++)
                dst[(offset + b) ^ x_or] = texel[b];
        }
    LogOnce("Resolve writeback: 0x%08X (%ux%u) written to guest memory%s", w.base, w.pitch, w.height, w.ticket == 0 ? " (waited)" : "");
}

void CommandProcessor::WriteBackResolves()
{
    std::vector<uint8_t> rgba;
    for (size_t i = 0; i < m_writebacks.size();)
    {
        if (!m_device->FetchRead(m_writebacks[i].ticket, rgba))
        {
            i++;
            continue;
        }
        const ResolveWriteback w = m_writebacks[i];
        m_writebacks.erase(m_writebacks.begin() + ptrdiff_t(i));
        WriteResolve(w, rgba);
    }
}

// Resolve (eDRAM mode copy): the rectangle is the bounding box of the draw's rectangle-list
// vertices. The destination texel of an eDRAM pixel has the same coordinates (Xenia
// texture_address.h); D3D9 resolves a tile to its place in the texture by moving the
// destination base, so the texture the whole frame lands in starts at
// base + Tiled2D(eDRAM origin) - Tiled2D(logical origin).
void CommandProcessor::Resolve(const CompiledShader& vs)
{
    using namespace Reg;
    const uint32_t copy_control = R(RB_COPY_CONTROL), dest_info = R(RB_COPY_DEST_INFO), dest_pitch = R(RB_COPY_DEST_PITCH);
    if (!EnsureTargets())
        return;
    FlushShadowLight(); // a soft-shadowed light's draws, before the target is read
    RtBandEnd();        // traced light a band has not had yet

    if (vs.translation.vertex_fetches.empty())
    {
        LogOnce("Resolve vertex shader %016llX fetches no vertices", static_cast<unsigned long long>(m_vs));
        return;
    }
    const auto& f = vs.translation.vertex_fetches[0];
    std::vector<uint8_t> vertices;
    const uint32_t first = IndexOffset(0, 2); // the rectangle's three auto-indexed vertices
    if ((f.format != 37 && f.format != 38 && f.format != 57) || !ReadVertexBuffer(f.fetchConstant, vertices) ||
        vertices.size() < (size_t(first) + 2) * f.stride * 4 + f.offset * 4 + 8)
    {
        LogOnce("Resolve rectangle (vertex format %u) could not be read", f.format);
        return;
    }
    float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f;
    for (uint32_t v = first; v < first + 3; v++)
    {
        float p[2];
        memcpy(p, vertices.data() + size_t(v) * f.stride * 4 + f.offset * 4, 8);
        x0 = std::min(x0, p[0]), y0 = std::min(y0, p[1]);
        x1 = std::max(x1, p[0]), y1 = std::max(y1, p[1]);
    }
    // Vertices are logical when the window offset is applied to them (PA_SU_SC_MODE_CNTL
    // bit 16), eDRAM coordinates otherwise.
    const uint32_t window = R(PA_SC_WINDOW_OFFSET);
    const int32_t wx = Signed15(window), wy = Signed15(window >> 16);
    const bool logical_vertices = ((R(PA_SU_SC_MODE_CNTL) >> 16) & 1) != 0;
    // The title's resolve rectangles have their corners on pixel edges in D3D coordinates
    // (e.g. -0.5..647.5 for pixels 0-647), so round to the nearest edge.
    int32_t lx0 = int32_t(std::floor(x0 + 0.5f)), ly0 = int32_t(std::floor(y0 + 0.5f));
    int32_t lx1 = int32_t(std::floor(x1 + 0.5f)), ly1 = int32_t(std::floor(y1 + 0.5f));
    if (!logical_vertices)
        lx0 -= wx, lx1 -= wx, ly0 -= wy, ly1 -= wy;
    // A resolve copies eDRAM, i.e. only the current tile: clip to the eDRAM surface (x in
    // [0, RB_SURFACE_INFO pitch), y >= 0 in eDRAM coordinates). The title's full-screen post
    // passes resolve (-0.5,-0.5)-(1279.5,719.5) in both tiles; without the clip the second
    // tile would also copy the first tile's half, which its clear-after-resolve has blanked.
    const int32_t surface_pitch = int32_t(R(RB_SURFACE_INFO) & 0x3FFF);
    if (surface_pitch != 0)
        lx0 = std::max(lx0, -wx), lx1 = std::min(lx1, surface_pitch - wx);
    ly0 = std::max(ly0, -wy);
    lx0 = std::clamp(lx0, 0, int32_t(TargetWidth())), lx1 = std::clamp(lx1, 0, int32_t(TargetWidth()));
    ly0 = std::clamp(ly0, 0, int32_t(TargetHeight())), ly1 = std::clamp(ly1, 0, int32_t(TargetHeight()));
    if (lx1 <= lx0 || ly1 <= ly0)
        return; // VERIFIED_NOOP: an empty resolve rectangle copies nothing.
    // In the host's pixels from here on (lx0..ly1 stay the title's).
    float surface_kx = 1.0f, surface_ky = 1.0f;
    SurfaceScale(uint32_t(surface_pitch), surface_kx, surface_ky);
    const Rhi::Rect rect = ToHost({lx0, ly0, lx1, ly1}, surface_kx, surface_ky);
    // Vertical predicated tiling (the DOWNPOUR titles, round 15): each band of a frame is resolved
    // with the window offset moved up (0,-192 ...) and RB_COPY_DEST_BASE moved down by as many
    // rows, with RB_COPY_DEST_PITCH's height cut by them (1280x720, 528, 336, 144). The base
    // below undoes the move, so the texture starts at the frame's top: its height is the
    // destination's plus the rows the base was moved. Sized by the band alone, the texture
    // was remade (and cleared) for every band and ended as the last band's 1280x144.
    const uint32_t dest_height = (dest_pitch >> 16) & 0x3FFF;
    const uint32_t pitch = dest_pitch & 0x3FFF, height = dest_height == 0 ? 0 : dest_height + uint32_t(std::max(0, -wy));
    // A full-size resolve of a scene drawn at the render resolution (see ScaledDraw) reads and
    // clears the scaled rectangle; the destination texture stays logical-size.
    const bool full_size = pitch == kTitleWidth && height == kTitleHeight;
    const bool scaled = (copy_control & 7) != 1 && m_scaled && m_scaled_drawn && !m_scene_resolved && full_size;
    // A resolve through another MSAA view of the scene's surface averages its pixels: the light shafts'
    // half-size copy of the scene is a resolve of (0,0)-(640,360) from surface 0A020280 (pitch 640,
    // 4xMSAA) with copy control 00100060, over the 1280x720 scene drawn on 14000500. (SurfaceViewScale)
    int32_t view_x = 1, view_y = 1;
    if (const uint32_t msaa = std::min((R(RB_SURFACE_INFO) >> 16) & 3, 2u); (copy_control & 7) == 0 && msaa != 0)
    {
        const auto it = m_logical_msaa_by_row.find(uint32_t(surface_pitch) * (msaa == 2 ? 2u : 1u));
        if (it != m_logical_msaa_by_row.end() && it->second == 0)
            view_x = msaa == 2 ? 2 : 1, view_y = 2;
    }
    const bool view = view_x != 1 || view_y != 1;
    const bool scaled_view = view && m_scaled && m_scaled_drawn && !m_scene_resolved;
    const Rhi::Rect source_rect = view ? ToHost({lx0 * view_x, ly0 * view_y, lx1 * view_x, ly1 * view_y}, surface_kx, surface_ky) : rect;
    const Rhi::Rect read_rect = scaled || scaled_view ? ScaleRect(source_rect) : source_rect;

    // Copies not supported yet still clear: the clear is independent of the copy (Xenia's
    // IssueCopy clears after any copy command, kNull included). Skipping it would leave e.g.
    // the shadow map's depth in the shared logical depth target for the scene that follows.
    // RB_COPY_CONTROL copy_src_select (bits 0-2): 0-3 colour target, 4 depth; copy_command
    // (bits 20-21): 0 raw, 1 convert, 2 constant one, 3 null (Xenia registers.h / xenos.h).
    bool supported = true;
    const uint32_t source = copy_control & 7, command = (copy_control >> 20) & 3;
    const bool depth = source == 4;
    if (source != 0 && !depth && !(source == 1 && m_rt1 != nullptr && !m_own_surface))
    {
        LogOnce("Resolve from colour target %u is not supported yet (cleared only)", source);
        supported = false;
    }
    else if (command > 1)
    {
        LogOnce("Resolve copy command %u is not supported yet (cleared only)", command);
        supported = false;
    }
    else if (depth && ((R(RB_DEPTH_INFO) >> 16) & 1) != 0)
    {
        // 20e4 float depth: copied as for 24-bit depth. Its R32_FLOAT copy (sampled as
        // k_24_8_FLOAT, format 23) holds the depth itself; the packed 8_8_8_8 view holds the
        // 24-bit unorm encoding, not the 20e4 bits.
        LogOnce("Resolve of 20e4 float depth: copied; its packed 8_8_8_8 view is 24-bit unorm, not 20e4");
    }
    // 6 8_8_8_8, 7 2_10_10_10, 24 16, 26 16_16_16_16, 30 16_FLOAT, 31 16_16_FLOAT, 32 16_16_16_16_FLOAT,
    // 36 32_FLOAT: copied in the target's own host format.
    else if (const uint32_t format = (dest_info >> 7) & 0x3F; format != 6 && format != 7 && format != 24 && format != 26 && format != 30 &&
                                                              format != 31 && format != 32 && format != 36)
    {
        LogOnce("Resolve to format %u is not supported yet (cleared only)", format);
        supported = false;
    }
    if (!supported)
    {
        if (Tracing())
            LOG_GPU(INFO, "  resolve (%d,%d)-(%d,%d) not copied, copy control %08X", lx0, ly0, lx1, ly1, copy_control);
        ClearAfterResolve(copy_control, read_rect);
        return;
    }

    const uint32_t pitch_aligned = (pitch + 31) & ~31u;
    if (pitch == 0 || height == 0)
        return; // VERIFIED_NOOP: an empty destination receives nothing.
    const int32_t ex0 = lx0 + wx, ey0 = ly0 + wy;
    // Bytes per texel of the destination (log2).
    const uint32_t dest_format = (dest_info >> 7) & 0x3F;
    const uint32_t dest_log2_bpp = depth ? 2 : dest_format == 26 || dest_format == 32 ? 3 : dest_format == 24 || dest_format == 30 ? 1 : 2;
    // RB_COPY_DEST_INFO copy_dest_exp_bias (bits 16-21, signed): the colour times 2^n. This title
    // stores its HDR scene as 16_16_16_16_FLOAT / 8 (003DF001) and 2_10_10_10 / 32 (003B0382).
    // RB_COLOR_INFO color_exp_bias (bits 20-25, signed) multiplies what shaders write; the target here
    // keeps the unscaled colour, so it is applied with the resolve's (the half-size blur: 00550658 is
    // times 32 in 16_16_16_16, resolved divided by 32 with 003B0D01).
    const int32_t exp_bias = depth ? 0 : (int32_t(dest_info << 10) >> 26) + (int32_t(R(RB_COLOR_INFO) << 6) >> 26);
    // Unorm destinations clamp. Not a target read as plain 2_10_10_10 (formats 2, 10): that is the
    // float scene's bits copied out and later drawn back the same way (surface 000202D0 to
    // 0x0AD50000 with 00000382, then PS A15C6C9C2D249375 into 000202D0, and the scene goes on in
    // 000C02D0). The float target holds the values throughout, so nothing is converted.
    const uint32_t source_format = (R(RB_COLOR_INFO) >> 16) & 0xF;
    const bool clamp = (dest_format == 6 || dest_format == 7 || dest_format == 24 || dest_format == 26) && source_format != 2 && source_format != 10;
    Rhi::Texture* const from = depth ? nullptr : source == 1 ? m_rt1.get() : m_rt.get();
    const uint32_t base = (R(RB_COPY_DEST_BASE) + uint32_t(Tiled2D(ex0, ey0, pitch_aligned, dest_log2_bpp) -
                                                           Tiled2D(lx0, ly0, pitch_aligned, dest_log2_bpp))) &
                          0x1FFFFFFF;

    ResolvedTexture& rt = m_resolved[base];
    const Rhi::Rect host_size = ToHost({0, 0, int32_t(pitch), int32_t(height)}, surface_kx, surface_ky);
    const uint32_t host_width = uint32_t(host_size.right), host_height = uint32_t(host_size.bottom);
    // (A float copy stays float: 8_8_8_8 targets are drawn into it.)
    const Rhi::Format copy_format = from != nullptr && dest_format != 6 ? from->GetFormat() : Rhi::Format::R8G8B8A8_UNORM;
    if (rt.texture == nullptr || rt.texture->Width() != host_width || rt.texture->Height() != host_height ||
        (copy_format != rt.texture->GetFormat() && copy_format != Rhi::Format::R8G8B8A8_UNORM))
    {
        Rhi::TextureDesc td;
        td.width = host_width;
        td.height = host_height;
        td.format = copy_format;
        td.render_target = true;
        td.clear_color[3] = 1; // cleared to opaque black below
        td.name = "resolved texture";
        rt.texture = m_device->CreateTexture(td);
        if (rt.texture == nullptr)
        {
            m_resolved.erase(base);
            return;
        }
        const float black[4] = {0, 0, 0, 1};
        {
            Rhi::ScopedMarker marker(*m_device, "Resolve target: first clear");
            m_device->ClearTexture(*rt.texture, black);
        }
        LOG_GPU(INFO, "Resolve target 0x%08X: %ux%u%s (copy base 0x%08X, window offset %d,%d), kept at %ux%u", base, pitch, height,
                depth ? ", depth" : "", R(RB_COPY_DEST_BASE), wx, wy, host_width, host_height);
    }
    rt.width = pitch, rt.height = height;
    // The title samples its depth copies as 8_8_8_8 and rebuilds depth from alpha, blue and green
    // (high to low byte, e.g. PS 5709F0B62A87117C), so the packed word is not red/blue swapped.
    rt.swap_rb = !depth && ((dest_info >> 24) & 1) != 0;
    rt.resolves++;
    if (Tracing())
        LOG_GPU(INFO, "  resolve (%d,%d)-(%d,%d) to 0x%08X %ux%u, copy %08X, vertices (%.1f,%.1f)-(%.1f,%.1f) logical %d", lx0, ly0, lx1, ly1, base,
                pitch, height, copy_control, x0, y0, x1, y1, int(logical_vertices));
    char name[96];
    snprintf(name, sizeof(name), "Resolve (%d,%d)-(%d,%d) to 0x%08X", lx0, ly0, lx1, ly1, base);
    Rhi::ScopedMarker marker(*m_device, name);
    // The band's scene depth, unless its own resolve (this title's comes before the colour's) gave it.
    // (Once a frame: this title clears the depth before the scene's last colour resolve.)
    if (!depth && full_size && m_tile_scene_drawn && !m_tile_depth_taken && !m_frame_depth_taken && !m_scene_resolved && m_depth != nullptr &&
        (m_scene_colour_base == 0 || base == m_scene_colour_base))
        m_scene.CaptureDepth(*m_depth, read_rect, scaled ? m_render_size[0] : RenderWidth(), scaled ? m_render_size[1] : RenderHeight(),
                             m_object_motion ? m_object_motion_rt.get() : nullptr, m_scene_depth_scale, m_scene_depth_offset);
    if (depth)
    {
        if (rt.depth == nullptr || rt.depth->Width() != host_width || rt.depth->Height() != host_height)
        {
            Rhi::TextureDesc td;
            td.width = host_width;
            td.height = host_height;
            td.format = Rhi::Format::R32_FLOAT;
            td.render_target = true;
            td.name = "resolved depth (k_24_8)";
            rt.depth = m_device->CreateTexture(td);
            if (rt.depth == nullptr)
            {
                LogOnce("Depth resolve: the R32_FLOAT copy could not be created");
                return;
            }
            const float zero[4] = {0, 0, 0, 0};
            m_device->ClearTexture(*rt.depth, zero);
        }
        if (scaled)
            PackDepth(*rt.texture, *rt.depth, rect, float(m_render_size[0]) / float(RenderWidth()),
                      float(m_render_size[1]) / float(RenderHeight()));
        else
            PackDepth(*rt.texture, *rt.depth, rect);
        // The scene's depth (full-size resolves; the shadow map and other small targets are not)
        // for the scene buffers export at the swap, at the scene's render resolution.
        if (full_size && m_tile_scene_drawn)
        {
            m_tile_depth_taken = m_frame_depth_taken = true;
            m_scene.CaptureDepth(*m_depth, read_rect, scaled ? m_render_size[0] : RenderWidth(), scaled ? m_render_size[1] : RenderHeight(),
                                 m_object_motion ? m_object_motion_rt.get() : nullptr, m_scene_depth_scale, m_scene_depth_offset);
        }
    }
    else if (scaled)
    {
        // Into the render-size copy; once the scene colour is complete it is upscaled into the
        // logical-size texture (or stretched, if the upscaler could not run).
        if (rt.low == nullptr || rt.low->Width() != m_render_size[0] || rt.low->Height() != m_render_size[1] || rt.low->GetFormat() != m_rt->GetFormat())
        {
            Rhi::TextureDesc td;
            td.width = m_render_size[0];
            td.height = m_render_size[1];
            td.format = m_rt->GetFormat();
            td.render_target = true;
            td.name = "resolved texture (render size)";
            rt.low = m_device->CreateTexture(td);
        }
        if (rt.low != nullptr)
        {
            // (With the resolve's exponent bias, as in the full-size texture: the upscaler takes this one.)
            if (exp_bias == 0)
                m_device->CopyTexture(*rt.low, uint32_t(read_rect.left), uint32_t(read_rect.top), *m_rt, uint32_t(read_rect.left), uint32_t(read_rect.top),
                                      uint32_t(read_rect.right - read_rect.left), uint32_t(read_rect.bottom - read_rect.top));
            else
                Stretch(*rt.low, read_rect, *m_rt, read_rect, false, std::ldexp(1.0f, exp_bias), false);
            const bool was_resolved = m_scene_resolved;
            NoteSceneColourResolve(base, rect.left, rect.top, rect.right, rect.bottom);
            // Other resolves (and the scene texture's own, before its tiles are complete: the
            // tiles' post-processing samples it) are stretched at once.
            if (base != m_scene_colour_base || !m_scene_resolved)
                Stretch(*rt.texture, rect, *rt.low, read_rect, false, 1.0f, clamp);
            else if (!was_resolved && m_scene_resolved && !UpscaleScene(*rt.texture, *rt.low))
                Stretch(*rt.texture, Rhi::Rect{0, 0, int32_t(RenderWidth()), int32_t(RenderHeight())}, *rt.low,
                        Rhi::Rect{0, 0, int32_t(m_render_size[0]), int32_t(m_render_size[1])});
            if (base == m_scene_colour_base && !was_resolved && m_scene_resolved)
                PhotoDepthOfField(*rt.texture);
        }
        else
            LogOnce("Render-size resolve texture could not be created");
    }
    else
    {
        // A stacked texture's slices: a rectangle past the destination's pitch lands whole 32x32-texel
        // tiles further on, in the next slices (32 columns a slice at a pitch of 32: draws 520-551 of a
        // title screen frame resolve (32 n, 0)-(32 n + 16, 16) to 0x0B818000 for n = 0 to 15).
        if (host_width == pitch && host_height == height && pitch == pitch_aligned && height <= 32 && pitch == 32 &&
            from->GetFormat() == rt.texture->GetFormat() && exp_bias == 0 && uint32_t(lx0) < pitch * kMaxStack)
        {
            if (rt.stack == nullptr || rt.stack->Height() != height || rt.stack->GetFormat() != from->GetFormat())
            {
                Rhi::TextureDesc td;
                td.width = pitch * kMaxStack;
                td.height = height;
                td.format = from->GetFormat();
                td.render_target = true;
                td.name = "resolved stack";
                rt.stack = m_device->CreateTexture(td);
            }
            const uint32_t w = std::min(uint32_t(lx1 - lx0), pitch * kMaxStack - uint32_t(lx0)), h = std::min(uint32_t(ly1 - ly0), height);
            if (rt.stack != nullptr && uint32_t(ly0) + h <= height)
                m_device->CopyTexture(*rt.stack, uint32_t(lx0), uint32_t(ly0), *from, uint32_t(lx0), uint32_t(ly0), w, h);
        }
        // (A destination smaller than the rectangle takes what fits.)
        const int32_t right = std::min(rect.right, int32_t(host_width)), bottom = std::min(rect.bottom, int32_t(host_height));
        const bool plain = from->GetFormat() == rt.texture->GetFormat() && exp_bias == 0 &&
                           (!clamp || from->GetFormat() == Rhi::Format::R8G8B8A8_UNORM);
        if (right > rect.left && bottom > rect.top)
        {
            if (view)
                Stretch(*rt.texture, rect, *from, read_rect, false, std::ldexp(1.0f, exp_bias), clamp);
            else if (plain)
                m_device->CopyTexture(*rt.texture, uint32_t(rect.left), uint32_t(rect.top), *from, uint32_t(rect.left), uint32_t(rect.top),
                                      uint32_t(right - rect.left), uint32_t(bottom - rect.top));
            else
                Stretch(*rt.texture, Rhi::Rect{rect.left, rect.top, right, bottom}, *from, Rhi::Rect{rect.left, rect.top, right, bottom}, false,
                        std::ldexp(1.0f, exp_bias), clamp);
        }
        if (full_size)
        {
            const bool was_resolved = m_scene_resolved;
            NoteSceneColourResolve(base, rect.left, rect.top, rect.right, rect.bottom);
            if (!was_resolved && m_scene_resolved && m_upscaler != nullptr && base == m_scene_colour_base)
                UpscaleScene(*rt.texture, *rt.texture);
            if (!was_resolved && m_scene_resolved && base == m_scene_colour_base)
                PhotoDepthOfField(*rt.texture);
        }
    }
    if (!depth && full_size)
        m_tile_scene_drawn = m_tile_depth_taken = false; // the next band's scene has not begun
    if (!depth && !scaled && host_width == pitch && host_height == height && dest_format == 6 && rt.texture->GetFormat() == Rhi::Format::R8G8B8A8_UNORM && pitch <= kWritebackMaxSize && height <= kWritebackMaxSize)
        RequestResolveWriteback(rt, base, pitch, height, dest_info & 7, rt.last_frame == ~0ull || m_frames > rt.last_frame + 2);
    rt.last_frame = m_frames;
    if (m_show_draw == 0 && (m_show_resolve == 0 || base == m_show_resolve))
        m_front = rt.texture.get();
    m_frame.resolves++;
    NoteBandClear(copy_control, read_rect, scaled ? float(m_render_size[1]) / float(kTitleHeight) : surface_ky,
                  scaled ? int32_t(m_render_size[0]) : int32_t(std::lround(float(kTitleWidth) * surface_kx)));
    ClearAfterResolve(copy_control, read_rect);
}

// A band's last resolve (m_band_clear): one across the whole width that clears colour.
void CommandProcessor::NoteBandClear(uint32_t copy_control, const Rhi::Rect& read_rect, float scale_y, int32_t full_width)
{
    m_band_clear.pending = false;
    if ((copy_control & 0x100) == 0 || read_rect.left > 0 || read_rect.right < full_width)
        return;
    const uint32_t v = Video::ReadRegister(Reg::RB_COLOR_CLEAR);
    m_band_clear = {true, Video::ReadRegister(Reg::PA_SC_WINDOW_OFFSET), read_rect, scale_y,
                    {float(v & 0xFF) / 255.0f, float((v >> 8) & 0xFF) / 255.0f, float((v >> 16) & 0xFF) / 255.0f, float(v >> 24) / 255.0f}};
}

// The next band's first draw: its window offset is the resolved band's moved up by that band's
// height (same x), so its rows follow the band's; they start cleared, as its eDRAM does.
void CommandProcessor::CarryBandClear()
{
    if (!m_band_clear.pending)
        return;
    Rhi::ScopedMarker marker(*m_device, "Band clear (carried)");
    const uint32_t window = Video::ReadRegister(Reg::PA_SC_WINDOW_OFFSET);
    if (window == m_band_clear.window)
        return; // still the resolved band
    m_band_clear.pending = false;
    const int32_t dy = Signed15(m_band_clear.window >> 16) - Signed15(window >> 16);
    const Rhi::Rect& band = m_band_clear.rect;
    const int32_t rows = int32_t(std::lround(float(dy) * m_band_clear.scale_y));
    if (Signed15(window) != Signed15(m_band_clear.window) || dy <= 0 || rows != band.bottom - band.top)
        return; // not the next band
    const Rhi::Rect next{band.left, band.bottom, band.right, std::min(band.bottom + rows, int32_t(m_rt->Height()))};
    if (next.bottom > next.top)
        m_device->ClearTexture(*m_rt, m_band_clear.rgba, &next);
}

// Where the 3D scene ends (--trace-draws). The scene is drawn on one 1280x720 surface (14000500) and its
// colour is resolved to one texture (0x0AD50000 at the crashed bus) more than once:
//   - after the fog, the part of the screen that distortion needs, or all of it, for the passes that read
//     the scene behind them;
//   - when everything in the world is drawn. Just before, the title clears the depth and leaves the colour
//     surface: the last draws are D3D's 24 empty points on surface 0A020280, the depth's 4xMSAA view.
// Then the last picture step reads that texture and is itself resolved over it. The upscaler takes the scene
// at the second kind, before that step.
void CommandProcessor::NoteSceneColourResolve(uint32_t base, int32_t left, int32_t top, int32_t right, int32_t bottom)
{
    if (m_scene_resolved || m_scene_draws_frame == 0 || right <= left || bottom <= top)
        return;
    if (m_scene_colour_base == 0)
        m_scene_colour_base = base;
    if (base != m_scene_colour_base || m_last_draw_surface == R(Reg::RB_SURFACE_INFO))
        return;
    m_scene_resolved = left <= 0 && top <= 0 && right >= int32_t(RenderWidth()) && bottom >= int32_t(RenderHeight());
}

bool CommandProcessor::JitterDraw(uint32_t prim) const
{
    return prim != 0x08 && SceneDraw();
}

bool CommandProcessor::SceneDraw() const
{
    return (m_jitter_on || m_upscaler != nullptr) && SceneCameraDraw();
}

// The row width (pixels across, MSAA samples counted as in SurfaceViewScale) of the colour
// surface being drawn.
uint32_t CommandProcessor::SurfaceRow() const
{
    const uint32_t surface = R(Reg::RB_SURFACE_INFO);
    const uint32_t pitch = surface & 0x3FFF, msaa = std::min((surface >> 16) & 3, 2u);
    return pitch * (msaa == 2 ? 2u : 1u);
}

// The scene's surfaces: those that depth-tested triangles are drawn on with the window scissor
// covering the screen's height. Condemned 2 also draws its objects with the scene camera at
// quarter size before the scene (Rock Bottom, 16:9: surface 05000140, pitch 320, no MSAA,
// scissor (0,0)-(320,184), resolved to the 320x180 texture that the motion-blur composite
// reads), after clearing that surface with the window scissor wide open. Taken for scene draws,
// they were drawn at the render resolution into a texture resolved at full size, and the
// composite smeared the picture under every upscaler.
void CommandProcessor::NoteSceneSurface(uint32_t prim, const Rhi::PipelineDesc& desc)
{
    if (prim == 0x08 || !desc.depth_test)
        return;
    if (!SceneTileScissor())
        return;
    if (m_scene_rows.insert(SurfaceRow()).second)
        LOG_GPU(INFO, "Scene surface: rows %u pixels wide (surface %08X)", SurfaceRow(), R(Reg::RB_SURFACE_INFO));
}

// A band (or tile) of the screen: the window scissor covers its whole width or height, and the
// viewport is exactly the screen's. This title draws its scene in three bands of the width; its
// 1600x1600 shadow maps have a wide enough scissor too, but a larger viewport.
bool CommandProcessor::SceneTileScissor() const
{
    const uint32_t vte = R(Reg::PA_CL_VTE_CNTL);
    if ((vte & 5u) != 5u)
        return false;
    const float half_width = std::fabs(RegFloat(Reg::PA_CL_VPORT_XSCALE)), half_height = std::fabs(RegFloat(Reg::PA_CL_VPORT_XSCALE + 2));
    if (std::fabs(2.0f * half_width - float(kTitleWidth)) > 1.0f || std::fabs(2.0f * half_height - float(kTitleHeight)) > 1.0f)
        return false;
    const uint32_t tl = R(Reg::PA_SC_WINDOW_SCISSOR_TL), br = R(Reg::PA_SC_WINDOW_SCISSOR_BR);
    const uint32_t left = tl & 0x3FFF, top = (tl >> 16) & 0x3FFF, right = br & 0x3FFF, bottom = (br >> 16) & 0x3FFF;
    if ((top == 0 && bottom >= kTitleHeight) || (left == 0 && right >= kTitleWidth))
        return true;
    return right <= kTitleWidth && bottom <= kTitleHeight;
}

bool CommandProcessor::SceneCameraDraw() const
{
    if (m_scene_resolved || !SceneTileScissor())
        return false;
    // Only on the scene's own surface (or a view of it): see NoteSceneSurface.
    if (m_scene_rows.count(SurfaceRow()) == 0)
        return false;
    if (m_scene_camera < 0)
    {
        // The frame being drawn is the one the next swap ends; its camera is set on the game
        // thread before its objects are drawn, so it is known by the time they reach us.
        Video::SceneCamera camera;
        m_scene_camera = Video::GetSceneCamera(m_last_swap + 1, camera) ? 1 : 0;
        m_scene_near = m_scene_camera == 1 ? -camera.view_to_clip[11] : 0.0f;
        // previous world to clip x (this eye's translation x this clip to eye-relative world)
        Video::SceneCamera last;
        float to_world[16];
        m_clip_to_previous_valid =
            m_scene_camera == 1 && Video::GetSceneCamera(m_last_swap, last) && SceneBuffers::ClipToEyeRelativeWorld(camera, to_world);
        for (uint32_t r = 0; m_clip_to_previous_valid && r < 4; r++)
            for (uint32_t c = 0; c < 4; c++)
            {
                const float* w = last.world_to_clip + r * 4;
                const double origin = double(w[0]) * camera.eye[0] + double(w[1]) * camera.eye[1] + double(w[2]) * camera.eye[2] + w[3];
                m_clip_to_previous[r * 4 + c] = float(double(w[0]) * to_world[c] + double(w[1]) * to_world[4 + c] +
                                                      double(w[2]) * to_world[8 + c] + origin * to_world[12 + c]);
            }
    }
    return m_scene_camera == 1;
}

namespace
{
    uint64_t Mix(uint64_t h, uint64_t v)
    {
        h ^= v + 0x9E3779B97F4A7C15ull + (h << 6) + (h >> 2);
        return h * 0xFF51AFD7ED558CCDull;
    }
}

bool CommandProcessor::NoteObjectDraw(const Geometry& g, const uint32_t* vs_constants, float (&to_previous)[16])
{
    // The cached GPU buffers stand for the guest buffers they copy (one per guest address and
    // layout, kept across frames); CPU-built geometry has only its shape.
    uint64_t key = Mix(Mix(m_vs, m_ps), (uint64_t(g.count) << 32) | g.base_vertex);
    key = Mix(key, uint64_t(g.gpu) | uint64_t(g.indexed) << 1);
    for (const auto& s : g.gpu_streams)
        key = Mix(key, reinterpret_cast<uintptr_t>(s.buffer));
    key = Mix(key, reinterpret_cast<uintptr_t>(g.gpu_index));

    // The title's scene shaders place a vertex with c0-c3 (clip x, y, z, w = dot(position, c)).
    DrawMatrix now;
    memcpy(now.m, vs_constants, sizeof(now.m));
    auto& next = m_draw_next[m_draw_current];
    const auto [head, first] = m_draw_keys[m_draw_current].try_emplace(key, kNoDraw);
    next.push_back(head->second);
    head->second = uint32_t(next.size() - 1);
    m_draw_matrices[m_draw_current].push_back(now);
    m_object_draws++;
    const uint32_t previous = m_draw_current ^ 1;
    const auto it = m_draw_keys[previous].find(key);
    if (it == m_draw_keys[previous].end() || !m_clip_to_previous_valid)
        return false;

    float still[4][4] = {}; // where the draw would have been, had only the camera moved
    for (uint32_t r = 0; r < 4; r++)
        for (uint32_t k = 0; k < 4; k++)
            for (uint32_t c = 0; c < 4; c++)
                still[r][c] += m_clip_to_previous[r * 4 + k] * now.m[k][c];
    const DrawMatrix* best = nullptr;
    float best_distance = 0.0f, best_step = 0.0f, best_turn = 0.0f;
    for (uint32_t draw = it->second; draw != kNoDraw; draw = m_draw_next[previous][draw])
    {
        const DrawMatrix& then = m_draw_matrices[previous][draw];
        float step = 0.0f, turn = 0.0f;
        for (const uint32_t r : {0u, 1u, 3u}) // x, y and w: z says no more than w
        {
            const float d = then.m[r][3] - still[r][3];
            step += d * d;
            for (uint32_t c = 0; c < 3; c++)
                turn += (then.m[r][c] - still[r][c]) * (then.m[r][c] - still[r][c]);
        }
        const float distance = step + 0.01f * turn; // the turn only decides between draws in one place
        if (best == nullptr || distance < best_distance)
            best = &then, best_distance = distance, best_step = step, best_turn = turn;
    }
    if (!(best_step <= kMaxObjectStep * kMaxObjectStep))
        return false;

    double to_then[4][4];
    if (best_step < 1e-4f && best_turn < 1e-6f) // stands still (within 1 cm: the constants' own rounding)
        for (uint32_t i = 0; i < 16; i++)
            to_then[i / 4][i % 4] = m_clip_to_previous[i];
    else
    {
        // then x inverse(now), by elimination on the transposes: now^T x^T = then^T.
        double a[4][8];
        for (uint32_t r = 0; r < 4; r++)
            for (uint32_t c = 0; c < 4; c++)
                a[r][c] = now.m[c][r], a[r][4 + c] = best->m[c][r];
        for (uint32_t c = 0; c < 4; c++)
        {
            uint32_t pivot = c;
            for (uint32_t r = c + 1; r < 4; r++)
                if (std::fabs(a[r][c]) > std::fabs(a[pivot][c]))
                    pivot = r;
            if (std::fabs(a[pivot][c]) < 1e-12)
                return false; // flat: the camera's motion
            std::swap(a[c], a[pivot]);
            for (uint32_t r = 0; r < 4; r++)
                if (r != c)
                {
                    const double f = a[r][c] / a[c][c];
                    for (uint32_t k = c; k < 8; k++)
                        a[r][k] -= f * a[c][k];
                }
        }
        for (uint32_t r = 0; r < 4; r++)
            for (uint32_t c = 0; c < 4; c++)
                to_then[c][r] = a[r][4 + c] / a[r][r];
    }
    // The shaders then shift x and y by c4.xy of w (r0.xy = r0.ww * C(4).xy + r0.xy), the same both
    // frames: undone before the matrix and done again after it.
    float shift[2];
    memcpy(shift, vs_constants + 16, sizeof(shift));
    for (uint32_t r = 0; r < 4; r++)
        to_then[r][3] -= to_then[r][0] * shift[0] + to_then[r][1] * shift[1];
    for (uint32_t c = 0; c < 4; c++)
        to_then[0][c] += shift[0] * to_then[3][c], to_then[1][c] += shift[1] * to_then[3][c];
    for (uint32_t i = 0; i < 16; i++)
        to_previous[i] = float(to_then[i / 4][i % 4]);
    m_object_matched++;
    return true;
}

const CommandProcessor::CompiledShader* CommandProcessor::GetMotionShader(bool pixel, const CompiledShader& original, uint64_t hash)
{
    auto [it, created] = m_motion_shaders.try_emplace(&original);
    CompiledShader& c = it->second;
    if (created)
    {
        std::string hlsl, error;
        if (!ObjectMotionShader::MakeVariant(original.translation.hlsl, pixel, hlsl, error))
            LOG_GPU(WARN, "Object motion: %s shader %016llX has no motion variant (%s); its draws get camera motion",
                    pixel ? "pixel" : "vertex", static_cast<unsigned long long>(hash), error.c_str());
        else if (!m_device->CompileShader(hlsl, pixel, c.bytecode, error))
            LOG_GPU(ERROR, "Object motion: %s shader %016llX's motion variant did not compile; its draws get camera motion:\n%s",
                    pixel ? "pixel" : "vertex", static_cast<unsigned long long>(hash), error.c_str());
        else
        {
            c.ok = true;
            c.translation = original.translation;
            c.translation.hlsl = std::move(hlsl);
        }
        if (!m_shader_dump_dir.empty() && c.ok)
        {
            char name[64];
            snprintf(name, sizeof(name), "%016llX_%s_motion.hlsl", static_cast<unsigned long long>(hash), pixel ? "ps" : "vs");
            std::ofstream(std::filesystem::path(m_shader_dump_dir) / name, std::ios::binary) << c.translation.hlsl;
        }
    }
    return c.ok ? &c : nullptr;
}

namespace
{
// The disc's D3D shader containers (Packages\*: flags 0x102A1000 pixel, +4 the header's size,
// +8 the microcode's, the microcode after the header) whose constant table
// (D3DXSHADER_CONSTANTTABLE in the header, big-endian: size 0x1C, creator, version
// 0xFFFF0300, count, entries at +28 of 20 bytes: name offset, register set (2 = float), index)
// has a float constant `name`: microcode hash (FNV-1a 64 over its bytes, as LoadShader) ->
// its register.
std::unordered_map<uint64_t, int32_t> IndexPackageConstant(std::filesystem::path dir, std::string name)
{
    std::unordered_map<uint64_t, int32_t> out;
    std::error_code ec;
    auto be = [](const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; };
    size_t files = 0, containers = 0;
    for (auto it = std::filesystem::recursive_directory_iterator(dir, ec); !ec && it != std::filesystem::recursive_directory_iterator();
         it.increment(ec))
    {
        if (!it->is_regular_file(ec) || it->file_size(ec) > (512u << 20))
            continue;
        std::ifstream f(it->path(), std::ios::binary);
        std::vector<uint8_t> d((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        files++;
        static const uint8_t kFlags[4] = {0x10, 0x2A, 0x10, 0x00};
        for (auto at = d.begin(); (at = std::search(at, d.end(), kFlags, kFlags + 4)) != d.end(); ++at)
        {
            const size_t a = size_t(at - d.begin());
            if (a + 12 > d.size())
                break;
            const uint32_t header = be(&d[a + 4]), micro = be(&d[a + 8]);
            if (header < 36 || header > 0x10000 || micro == 0 || micro > 0x10000 || (micro % 4) != 0 || a + header + micro > d.size())
                continue;
            containers++;
            for (size_t t = a + 8; t + 28 <= a + header; t += 4)
            {
                if (be(&d[t]) != 0x1C || be(&d[t + 8]) != 0xFFFF0300 || be(&d[t + 16]) != 28)
                    continue;
                const uint32_t n = be(&d[t + 12]);
                for (uint32_t i = 0; i < n && i < 256 && t + 28 + 20 * (i + 1) <= a + header; i++)
                {
                    const uint8_t* e = &d[t + 28 + 20 * i];
                    const size_t name_at = t + be(e);
                    if ((be(e + 4) >> 16) != 2 || name_at + name.size() + 1 > a + header ||
                        memcmp(&d[name_at], name.c_str(), name.size() + 1) != 0)
                        continue;
                    uint64_t h = 0xCBF29CE484222325ull;
                    for (size_t k = 0; k < micro; k++)
                        h = (h ^ d[a + header + k]) * 0x100000001B3ull;
                    out[h] = int32_t(be(e + 4) & 0xFFFF);
                }
                break;
            }
        }
    }
    LOG_GPU(INFO, "Emissive: %zu pixel shaders with %s in %zu shader containers of %zu files in %s", out.size(), name.c_str(), containers,
            files, dir.string().c_str());
    return out;
}
} // namespace

// A pixel shader's constant by name (Video::EmissiveSources), from the packages' index; -1 if
// it has none (or the index is still being built).
int32_t CommandProcessor::PixelConstantRegister(Shader& s, const char* name)
{
    if (s.emissive_register != -2)
        return s.emissive_register;
    if (name == nullptr)
        return s.emissive_register = -1;
    if (m_package_constants_state == 0)
    {
        m_package_constants_state = 1;
        std::filesystem::path dir;
        if (!Vfs::Resolve("d:\\Packages", dir))
            m_package_constants_state = 2;
        else
            m_package_constants_future = std::async(std::launch::async, IndexPackageConstant, dir, std::string(name));
    }
    if (m_package_constants_state == 1)
    {
        if (m_package_constants_future.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
            return -1;
        m_package_constants = m_package_constants_future.get();
        m_package_constants_state = 2;
    }
    const auto it = m_package_constants.find(s.hash);
    return s.emissive_register = it != m_package_constants.end() ? it->second : -1;
}

bool CommandProcessor::DrawEmissive(const uint32_t* vs_constants, const uint32_t* ps_constants, float (&out)[3])
{
    for (const Video::EmissiveSource& e : Video::EmissiveSources())
    {
        float c[4];
        if (!e.pixel_constant)
        {
            if (e.vertex_register >= 256)
                continue;
            memcpy(c, &vs_constants[4 * e.vertex_register], 16);
        }
        else
        {
            const auto it = m_shaders.find(m_ps);
            if (it == m_shaders.end())
                continue;
            const int32_t reg = PixelConstantRegister(it->second, e.name);
            if (reg < 0 || reg >= 256)
                continue;
            memcpy(c, &ps_constants[4 * reg], 16);
        }
        if (!(c[0] >= 0.0f && c[1] >= 0.0f && c[2] >= 0.0f && c[0] <= 64.0f && c[1] <= 64.0f && c[2] <= 64.0f) ||
            c[0] + c[1] + c[2] < 0.003f || std::max(c[0], std::max(c[1], c[2])) < e.min_level)
            continue;
        for (int i = 0; i < 3; i++)
            out[i] = c[i] * e.scale;
        return true;
    }
    return false;
}

void CommandProcessor::CaptureDraw(const Geometry& g, const CompiledShader& vs, uint32_t prim, const uint32_t* vs_constants,
                                   const uint32_t* ps_constants, const uint32_t* shared, bool alpha_test, const CompiledShader& ps)
{
    if (m_capture_failed || m_capture_built == m_last_swap + 1)
        return;
    if (!m_capture_started)
    {
        m_capture_started = true;
        m_captured.draws.clear();
        m_captured.vertex_count = 0;
        m_emissive_draws = 0;
        m_opaque_alpha_tested = 0;
        m_capture_keys.clear();
        m_capture_skipped = 0;
        m_capture_camera = Video::GetSceneCamera(m_last_swap + 1, m_captured.camera) &&
                           SceneBuffers::ClipToEyeRelativeWorld(m_captured.camera, m_captured.clip_to_world);
        if (m_capture_camera && m_capture_buffers[0] == nullptr)
        {
            m_capture_buffers[0] = m_device->CreateStreamOutputBuffer(kCaptureBytes, "ray tracing geometry capture 0");
            m_capture_buffers[1] = m_device->CreateStreamOutputBuffer(kCaptureBytes, "ray tracing geometry capture 1");
            if (m_capture_buffers[0] == nullptr || m_capture_buffers[1] == nullptr)
            {
                LOG_GPU(WARN, "Scene capture: no stream-output buffer (no ray tracing on this device): nothing is captured");
                m_capture_failed = true;
                return;
            }
        }
    }
    if (!m_capture_camera)
        return;
    // Triangles stream output writes: lists as they are, strips as one triangle per vertex
    // after the second (no strip cuts: the renderer has no primitive reset).
    const uint32_t vertices = prim == 0x04 ? g.count - g.count % 3 : g.count >= 3 ? (g.count - 2) * 3 : 0;
    if (vertices == 0)
        return;
    // Once per frame for the same geometry and placement.
    uint64_t key = Mix(m_vs, (uint64_t(g.count) << 32) | g.base_vertex);
    key = Mix(key, uint64_t(g.indexed) | uint64_t(prim) << 1);
    for (const auto& s : g.gpu_streams)
        key = Mix(key, reinterpret_cast<uintptr_t>(s.buffer));
    key = Mix(key, reinterpret_cast<uintptr_t>(g.gpu_index));
    const uint64_t identity = key; // without the constants (the camera is in them)
    key = Mix(key, XXH3_64bits(vs_constants, sizeof(uint32_t) * 1024));
    if (!m_capture_keys.try_emplace(key, uint32_t(m_captured.draws.size())).second)
        return;
    if (uint64_t(m_captured.vertex_count + vertices) * Rhi::kCapturedVertexBytes > kCaptureBytes)
    {
        m_capture_skipped++;
        return;
    }

    if (ps.material == nullptr)
        ps.material = std::make_unique<MaterialShader>(MaterialShader::Read(ps.translation.hlsl));
    const MaterialShader& material = *ps.material;
    const uint32_t uv = uint32_t(std::max<int>(material.uv, 0));
    auto [shader_it, created] = m_capture_shaders.try_emplace({&vs, uv * 2 + (material.uv_zw ? 1 : 0)});
    CompiledShader& cvs = shader_it->second;
    if (created)
    {
        std::string hlsl, error;
        if (!ObjectMotionShader::MakeCaptureVariant(vs.translation.hlsl, uv, material.uv_zw, hlsl, error))
            LOG_GPU(WARN, "Scene capture: vertex shader %016llX has no capture variant (%s); its draws are not captured",
                    static_cast<unsigned long long>(m_vs), error.c_str());
        else if (!m_device->CompileShader(hlsl, false, cvs.bytecode, error))
            LOG_GPU(ERROR, "Scene capture: vertex shader %016llX's capture variant did not compile; its draws are not captured:\n%s",
                    static_cast<unsigned long long>(m_vs), error.c_str());
        else
            cvs.ok = true;
    }
    if (!cvs.ok)
        return;
    Rhi::PipelineDesc desc;
    desc.vertex_shader = &cvs.bytecode;
    desc.elements = g.desc.elements;
    desc.topology = g.desc.topology;
    desc.stream_output = true;
    std::string pkey;
    Append(pkey, desc.vertex_shader);
    for (const auto& e : desc.elements)
        Append(pkey, e);
    Append(pkey, desc.topology);
    auto [pipeline_it, made] = m_capture_pipelines.try_emplace(pkey);
    if (made)
    {
        const auto t0 = std::chrono::steady_clock::now();
        pipeline_it->second = m_device->CreatePipeline(desc);
        m_work_frame.pipeline_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        m_work_frame.pipelines++;
    }
    if (pipeline_it->second == nullptr)
        return;

    Rhi::ScopedMarker marker(*m_device, "Scene capture");
    // The viewport epilogue as the identity (c18 scale 1, c19 offset 0) and no half-pixel
    // offset (c16.zw): the variant sees the guest's own clip position.
    uint32_t constants[220];
    memcpy(constants, shared, sizeof(constants));
    const float one = 1.0f, zero = 0.0f;
    for (uint32_t i = 0; i < 3; i++)
        memcpy(&constants[72 + i], &one, 4);
    memcpy(&constants[75], &zero, 4);
    for (uint32_t i = 76; i < 80; i++)
        memcpy(&constants[i], &zero, 4);
    memcpy(&constants[66], &zero, 4);
    memcpy(&constants[67], &zero, 4);
    m_device->SetStreamOutput(m_capture_buffers[m_capture_index].get(), m_captured.draws.empty());
    m_device->SetPipeline(*pipeline_it->second);
    m_device->SetConstants(Rhi::ConstantBlock::Vertex, vs_constants, sizeof(uint32_t) * 1024);
    m_device->SetConstants(Rhi::ConstantBlock::Shared, constants, sizeof(constants));
    m_device->SetConstants(Rhi::ConstantBlock::Previous, m_captured.clip_to_world, sizeof(m_captured.clip_to_world));
    for (uint32_t s = 0; s < g.gpu_streams.size(); s++)
        m_device->SetVertexBuffer(s, *g.gpu_streams[s].buffer, 0, g.gpu_streams[s].buffer->Size(), g.gpu_streams[s].stride);
    if (g.gpu_index != nullptr)
        m_device->SetIndexBuffer(*g.gpu_index, 0, g.gpu_index->Size(), g.gpu_index32);
    if (g.indexed)
        m_device->DrawIndexed(g.count, int32_t(g.base_vertex));
    else
        m_device->Draw(g.count, g.base_vertex);
    m_device->SetStreamOutput(nullptr, false);
    CapturedDraw d;
    d.first_vertex = m_captured.vertex_count;
    d.vertex_count = vertices;
    d.vs = m_vs;
    d.ps = m_ps;
    d.identity = identity;
    if (m_rt_shadows)
    {
        const uint64_t object = CasterKey(g);
        m_captured_objects[object] = m_last_swap + 1;
        const auto caster = m_casters.find(object);
        if (caster != m_casters.end() && m_last_swap + 1 - caster->second.frame < 4)
            d.shadow_group = caster->second.group;
    }
    d.alpha_test = alpha_test;
    // shared: bindless indices for s0-s15 by kind (c0-c3 2D, c4-c7 3D, c8-c11 cube), then the
    // samplers (c12-c15); 2D index 0 is the default black texture. The material's colour is
    // the first 2D texture that is not a normal map (DXN, format 49: two channels, z rebuilt
    // in the shader) nor a resolved frame. Condemned 2's reflective materials put the normal
    // map at fetch constant 0 and the DXT colour map after it (Rock Bottom's concrete, PS
    // 46EC5B7D289137CA: tf0 DXN, tf1 DXT1); read as colour, the normal map's (x, y, 0) bounced
    // olive-yellow light.
    d.texture = 0;
    d.sampler = 0;
    const auto take = [&](uint32_t n) {
        const uint32_t fetch1 = R(Reg::FETCH_CONSTANTS + 6 * n + 1);
        if (n >= 16 || shared[n] == 0 || (fetch1 & 0x3F) == 49 || m_resolved.count(fetch1 & 0x1FFFF000) != 0)
            return false;
        d.texture = shared[n] & 0x7FFFF; // (without its exponent and gamma flag)
        d.sampler = shared[48 + n];
        return true;
    };
    // What the shader says first (material_shader.h); a first texture otherwise.
    bool found = false;
    for (const MaterialShader::Colour& c : material.colours)
        if (!c.IsNormalMap(ps_constants) && take(c.sampler))
        {
            found = true;
            c.Tint(ps_constants, d.tint);
            break;
        }
    for (uint32_t n = 0; n < 16 && !found && material.uv < 0; n++)
        found = take(n);
    if (material.mask_sampler >= 0 && material.mask_sampler < 16 && shared[material.mask_sampler] != 0)
    {
        d.alpha_test = true;
        d.mask_channel = material.mask_channel;
        d.mask_reference = material.MaskReference(ps_constants);
        const uint32_t mask = shared[material.mask_sampler] & 0x7FFFF;
        if (d.texture == 0)
            d.texture = mask, d.sampler = shared[48 + material.mask_sampler];
        d.mask_texture = mask != d.texture ? mask : 0;
    }
    d.has_texture = d.texture != 0;
    // An alpha test cannot cut a draw whose texture's alpha is 1 everywhere (Sneak King turns it
    // on for every draw): it is opaque for ray tracing (the opaque structures, the static cache).
    if (d.alpha_test && d.has_texture && d.mask_channel == 3 && m_opaque_textures.count(d.mask_texture != 0 ? d.mask_texture : d.texture) != 0)
    {
        d.alpha_test = false;
        m_opaque_alpha_tested++;
    }
    if (const auto m = m_texture_materials.find(d.texture); d.has_texture && m != m_texture_materials.end())
    {
        d.roughness = m->second.roughness;
        d.metallic = m->second.metallic;
        std::memcpy(d.emissive, m->second.emissive, sizeof(d.emissive));
        m_emissive_draws += d.emissive[0] + d.emissive[1] + d.emissive[2] > 0.0f;
    }
    else if (!Video::EmissiveSources().empty() && DrawEmissive(vs_constants, ps_constants, d.emissive))
        m_emissive_draws++;
    m_captured.draws.push_back(d);
    m_captured.vertex_count += vertices;
}

void CommandProcessor::EndCaptureFrame(uint64_t swap_index)
{
    if (m_observer != nullptr)
        m_observer->OnFrameEnd();
    if (m_capture_built != swap_index)
        BuildCapture(swap_index);
    if (m_capture_view != nullptr)
        m_present = m_capture_view;
    m_capture_view = nullptr;
}

uint64_t CommandProcessor::CasterKey(const Geometry& g)
{
    return Mix(reinterpret_cast<uintptr_t>(g.gpu_index), g.count);
}

void CommandProcessor::NoteShadowMapDraw(const Geometry& g)
{
    if (std::exchange(m_shadow_map_used, false))
        m_shadow_map_draws.clear();
    if (m_casters.size() > 4096) // index buffers come and go with the levels
        m_casters.clear(), m_captured_objects.clear();
    m_shadow_map_draws.emplace_back(CasterKey(g), g.count);
    m_casters[CasterKey(g)] = {m_last_swap + 1, ShadowGroup()};
}

bool CommandProcessor::ShadowCastersCaptured() const
{
    uint64_t all = 0, captured = 0;
    for (const auto& [object, count] : m_shadow_map_draws)
    {
        all += count;
        const auto it = m_captured_objects.find(object);
        captured += it != m_captured_objects.end() && it->second == m_last_swap + 1 && m_casters.count(object) != 0 ? count : 0;
    }
    return all != 0 && captured * 10 >= all * 9;
}

void CommandProcessor::BuildCapture(uint64_t swap_index)
{
    m_reflection_frame = 0; // its buffers and eye are the last build's: fetched again (RtReflectionsBound)
    const bool had = m_capture_started && m_capture_camera && !m_captured.draws.empty();
    m_capture_started = false;
    if (m_observer == nullptr || !had)
        return;
    m_captured.frame = swap_index;
    m_captured.positions = m_capture_buffers[m_capture_index].get();
    m_capture_index ^= 1; // the next frame captures into the other buffer
    m_captured.width = RenderWidth();
    m_captured.height = RenderHeight();
    m_captured.frame_texture = m_front;
    FlushRegisterLights(swap_index);
    {
        std::unordered_map<uint64_t, uint32_t> nth;
        for (CapturedDraw& d : m_captured.draws)
        {
            const uint32_t n = nth[d.identity]++;
            d.cache_key = n == 0 ? d.identity : XXH3_64bits_withSeed(&d.identity, sizeof(d.identity), n);
        }
    }
    Video::GetSceneLights(swap_index, m_captured.lights);
    if ((m_capture_frames++ % 600) == 0)
        LOG_GPU(INFO, "Scene capture: frame %llu, %zu draws (%u emissive, %u alpha-tested with an opaque texture), %u triangles, %zu lights%s",
                static_cast<unsigned long long>(swap_index), m_captured.draws.size(), m_emissive_draws, m_opaque_alpha_tested,
                m_captured.vertex_count / 3,
                m_captured.lights.size(),
                m_capture_skipped != 0 ? (", " + std::to_string(m_capture_skipped) + " left out (buffer full)").c_str() : "");
    m_capture_view = m_observer->OnSceneCaptured(m_captured);
}

void CommandProcessor::EndObjectFrame()
{
    if (!m_object_motion)
        return;
    if (m_object_draws != 0 && (m_object_frames++ % 600) == 0)
        LOG_GPU(INFO, "Object motion: frame %llu, %u scene draws with motion, %u (%.0f%%) matched to the previous frame",
                static_cast<unsigned long long>(m_last_swap + 1), m_object_draws, m_object_matched,
                100.0 * double(m_object_matched) / double(m_object_draws));
    // A frame without scene draws (menus, loading) breaks the chain: nothing to match next.
    m_draw_current ^= 1;
    m_draw_keys[m_draw_current].clear();
    m_draw_next[m_draw_current].clear();
    m_draw_matrices[m_draw_current].clear();
    if (m_object_draws == 0)
    {
        m_draw_keys[m_draw_current ^ 1].clear();
        m_draw_next[m_draw_current ^ 1].clear();
        m_draw_matrices[m_draw_current ^ 1].clear();
    }
    m_object_draws = m_object_matched = 0;
}

// eDRAM surface views. eDRAM is addressed in tiles of 80x16 samples (Xenia render target
// cache, xenos.h kEdramTileWidthSamples / kEdramTileHeightSamples); a pixel is 1x1 samples
// at 1xMSAA, 1x2 at 2x and 2x2 at 4x, so a 2x tile is 80x8 pixels and a 4x tile 40x8. Two
// surfaces with the same row width in samples (RB_SURFACE_INFO pitch x horizontal samples)
// and the same eDRAM bases lay their tiles out identically, and pixel (x, y) of one is pixel
// (x * sx1 / sx0, y * sy1 / sy0) of the other: the mapping is linear, tile by tile.
//
// The logical target holds the pixels of the scene's surface. Condemned 2 clears it at the
// start of each tile through two views (draws 124-127 of a Rock Bottom frame):
// rectangle (-0.5,-0.5)-(319.5,719.5) on surface 070201B8 (pitch 440, 4xMSAA) and
// (639.5,-0.5)-(671.5,719.5) on surface 0E010370 (pitch 880, 2xMSAA), colour base 0, depth base
// 0x400, z func ALWAYS, colour mask 0xFFFF; i.e. 2x pixels 0-640 and 640-672, the whole tile.
// Drawn unscaled, the 4x clear covered only 0-320 and depth left in 320-640 kept the scene
// out of a patch near the tile seam (the white bar). Clears through such a view (rectangle
// lists that write with z func ALWAYS or without depth, no blend) are scaled into logical
// pixels; other draws through a mismatched view are drawn as before and logged once.
// Returns true and sets the factors when the draw is mapped.
bool CommandProcessor::SurfaceViewScale(uint32_t prim, const Rhi::PipelineDesc& desc, float& kx, float& ky)
{
    const uint32_t surface = R(Reg::RB_SURFACE_INFO);
    const uint32_t pitch = surface & 0x3FFF, msaa = std::min((surface >> 16) & 3, 2u);
    if (pitch == 0)
        return false;
    auto samples_x = [](uint32_t m) { return m == 2 ? 2u : 1u; };
    auto samples_y = [](uint32_t m) { return m == 0 ? 1u : 2u; };
    const uint32_t row = pitch * samples_x(msaa);
    // The scene's draws (depth-tested triangles) set the logical MSAA for their row width.
    if (prim != 0x08 && desc.depth_test)
    {
        m_logical_msaa_by_row[row] = msaa;
        return false;
    }
    const auto it = m_logical_msaa_by_row.find(row);
    if (it == m_logical_msaa_by_row.end() || it->second == msaa)
        return false;
    const uint32_t logical = it->second;
    // A rectangle that writes no colour (blend then changes nothing: Scaleform's stencil clear
    // before its masks, eDRAM mode 5) is a clear as well.
    const bool clear = prim == 0x08 && (!desc.blend || desc.write_mask == 0) &&
                       (!desc.depth_test || desc.depth_func == Rhi::CompareFunc::Always);
    // Draws that write nothing (colour mask 0, no depth test or write, no stencil): a Rock
    // Bottom frame has 24 single points of VS 61722CF30BD5FA6F (position 0,0,0,1, no fetches, no
    // memory export) through surfaces 028200A0 and 070201B8, scissor 16x16, RB_DEPTHCONTROL 0,
    // RB_COLOR_MASK 0, and no EVENT_WRITE around them. Unscaled or not, they change nothing.
    if (desc.write_mask == 0 && !desc.depth_test && !desc.depth_write && !desc.stencil_test)
    {
        LogOnce("Draw through surface %08X (pitch %u, MSAA mode %u) writes no colour, depth or stencil: nothing to map",
                surface, pitch, msaa);
        return false;
    }
    if (!clear)
    {
        LogOnce("Draw through surface %08X (pitch %u, MSAA mode %u) into the logical target of MSAA mode %u: drawn unscaled",
                surface, pitch, msaa, logical);
        return false;
    }
    kx = float(samples_x(msaa)) / float(samples_x(logical));
    ky = float(samples_y(msaa)) / float(samples_y(logical));
    LogOnce("Clear through surface %08X (pitch %u, MSAA mode %u) mapped into the logical target of MSAA mode %u: x %.2f, y %.2f",
            surface, pitch, msaa, logical, kx, ky);
    return true;
}

// Clears between predicated tiles. After resolving a tile the title clears the eDRAM for the
// next one with window offset 0 and the window scissor wide open (PA_SC_WINDOW_SCISSOR_BR
// 0x2000,0x2000): rectangles in eDRAM coordinates, e.g. draws 1015-1016 of a 21:9 level frame
// (rect lists on surfaces 0E010370 and 070201B8, colour mask 0xFFFF, z func ALWAYS) between
// tile 2 (window offset -544) and tile 3 (-1088). The host's logical target ignores the window
// offset (file comment), so drawn once such a clear covered only the first tile's logical pixels:
// every later tile kept the depth of what was last drawn there, and at 21:9 the 32 columns
// 1088-1119 (tile 3's HUD pass writes them after tile 2's resolve cleared them) rejected all of
// tile 2's scene, a strip of stale HUD at the seam. The eDRAM is the same memory for every tile
// and each tile is resolved before the next is drawn, so the clear is drawn again at each tile's
// logical x (this frame's tiles, or the last frame's before they are seen).
// Returns the extra x shifts (none for any other draw).
std::vector<int32_t> CommandProcessor::TileClearShifts(uint32_t prim, const Rhi::PipelineDesc& desc, uint32_t window_br)
{
    std::vector<int32_t> shifts;
    // (A rectangle that writes no colour clears too, blend or not: the menus' stencil clears
    // before their Scaleform masks, which left tile 2's stencil stale: the noisy rectangle.)
    if (prim != 0x08 || (desc.blend && desc.write_mask != 0) || (desc.depth_test && desc.depth_func != Rhi::CompareFunc::Always))
        return shifts;
    if (R(Reg::PA_SC_WINDOW_OFFSET) != 0 || (window_br & 0x3FFF) < 0x2000)
        return shifts;
    const uint32_t surface = R(Reg::RB_SURFACE_INFO);
    const uint32_t pitch = surface & 0x3FFF, msaa = std::min((surface >> 16) & 3, 2u);
    if (m_logical_msaa_by_row.count(pitch * (msaa == 2 ? 2u : 1u)) == 0)
        return shifts; // not the tiled scene surface (or a view of it)
    for (const std::vector<int32_t>* tiles : {&m_tile_x, &m_tile_x_last})
        for (const int32_t x : *tiles)
            if (std::find(shifts.begin(), shifts.end(), x) == shifts.end())
                shifts.push_back(x);
    if (!shifts.empty())
        LogOnce("Tile clears (window offset 0, eDRAM coordinates) are drawn at every tile's logical x as well");
    return shifts;
}

bool CommandProcessor::ScaledDraw()
{
    if (!m_scaled || m_scene_resolved)
        return false;
    const uint32_t surface = R(Reg::RB_SURFACE_INFO);
    if (SceneDraw())
    {
        if (!m_scaled_drawn)
            m_scaled_surface = surface;
        m_scaled_drawn = true;
        return true;
    }
    if (m_scaled_drawn && surface == m_scaled_surface)
    {
        if (m_partial_scene_draws++ < 3)
        {
            const uint32_t tl = R(Reg::PA_SC_WINDOW_SCISSOR_TL), br = R(Reg::PA_SC_WINDOW_SCISSOR_BR);
            LOG_GPU(INFO, "Upscaler: frame %llu draw %u, scissor (%u,%u)-(%u,%u), is drawn at the render resolution with the scene",
                    static_cast<unsigned long long>(m_last_swap + 1), m_draw_in_frame, tl & 0x3FFF, (tl >> 16) & 0x3FFF, br & 0x3FFF,
                    (br >> 16) & 0x3FFF);
        }
        return true;
    }
    return false;
}

Rhi::Rect CommandProcessor::ScaleRect(const Rhi::Rect& r) const
{
    const float sx = float(m_render_size[0]) / float(RenderWidth()), sy = float(m_render_size[1]) / float(RenderHeight());
    return {int32_t(std::lround(float(r.left) * sx)), int32_t(std::lround(float(r.top) * sy)), int32_t(std::lround(float(r.right) * sx)),
            int32_t(std::lround(float(r.bottom) * sy))};
}

void CommandProcessor::UpdateUpscaler()
{
    if (m_device == nullptr)
        return;
    const auto setting = Port::Config::Get().upscaler;
    const auto mode = Port::Config::Get().upscaler_mode;
    // DLSS Ray Reconstruction denoises the ray-traced GI (ReSTIR's) in place of NRD.
    const bool rr = setting == Port::Config::Upscaler::Dlss && Port::Config::Get().rt_ray_reconstruction && m_rt_gi &&
                    m_observer != nullptr && (Port::Config::Get().rt_restir || Port::Config::Get().rt_path_tracing);
    const int key = int(setting) | int(mode) << 4 | int(rr) << 8;
    const uint32_t w = RenderWidth(), h = RenderHeight();
    if (m_retired_frames > 0 && --m_retired_frames == 0)
        m_retired_upscaler.reset();
    if (key == m_upscaler_setting && w == m_upscaler_size[0] && h == m_upscaler_size[1])
        return;
    m_upscaler_setting = key;
    m_upscaler_size[0] = w, m_upscaler_size[1] = h;
    if (m_upscaler != nullptr)
    {
        m_retired_upscaler = std::move(m_upscaler);
        m_retired_frames = 4;
    }
    m_upscaler_reset = true;
    m_scaled = false;
    m_render_size[0] = w, m_render_size[1] = h;
    m_jitter_phases = 8;
    if (setting == Port::Config::Upscaler::Off)
    {
        LOG_GPU(INFO, "Upscaler: off");
        return;
    }
    Rhi::UpscalerDesc desc;
    desc.kind = setting == Port::Config::Upscaler::Xess   ? Rhi::UpscalerKind::Xess
                : setting == Port::Config::Upscaler::Dlss ? Rhi::UpscalerKind::Dlss
                                                           : Rhi::UpscalerKind::Fsr;
    // Port::Config::UpscalerMode is in Rhi::UpscalerQuality's order.
    static constexpr Rhi::UpscalerQuality kModes[] = {Rhi::UpscalerQuality::Native, Rhi::UpscalerQuality::Quality,
                                                      Rhi::UpscalerQuality::Balanced, Rhi::UpscalerQuality::Performance,
                                                      Rhi::UpscalerQuality::UltraPerformance};
    static constexpr const char* kModeNames[] = {"native", "Quality", "Balanced", "Performance", "Ultra Performance"};
    const size_t m = std::min(size_t(mode), std::size(kModes) - 1);
    desc.quality = kModes[m];
    const float ratio = Rhi::UpscaleRatio(desc.quality);
    desc.display_width = w;
    desc.display_height = h;
    desc.render_width = std::max(1u, uint32_t(std::lround(float(w) / ratio)));
    desc.render_height = std::max(1u, uint32_t(std::lround(float(h) / ratio)));
    desc.ray_reconstruction = rr;
    m_upscaler = m_device->CreateUpscaler(desc);
    if (m_upscaler == nullptr)
    {
        LOG_GPU(WARN, "Upscaler: not available, the scene is drawn without it");
        return;
    }
    uint32_t rw = 0, rh = 0;
    m_upscaler->RenderSize(rw, rh);
    if (rw == 0 || rh == 0 || rw > w || rh > h)
    {
        LOG_GPU(ERROR, "Upscaler: %s asks for a render size of %ux%u for %ux%u, not used", m_upscaler->Name().c_str(), rw, rh, w, h);
        m_upscaler.reset();
        return;
    }
    m_render_size[0] = rw, m_render_size[1] = rh;
    m_mode_render_size[0] = rw, m_mode_render_size[1] = rh;
    m_upscaler->MinRenderSize(m_min_render_size[0], m_min_render_size[1]);
    m_drs_scale = 1.0f;
    m_drs_gpu_ms = 0.0f;
    m_drs_frames = 0;
    m_drs_target = -1.0f;
    m_scaled = rw != w || rh != h;
    // As FSR and DLSS advise: 8 phases at native resolution, 8 x ratio^2 below it, so the
    // jitter covers each display pixel.
    const float r = float(w) / float(rw);
    m_jitter_phases = std::max(8u, uint32_t(std::ceil(8.0f * r * r - 0.01f)));
    if (m_scaled)
        LOG_GPU(INFO, "Upscaler: %s, %s mode: the scene at %ux%u, upscaled to %ux%u (%u jitter phases)", m_upscaler->Name().c_str(),
                kModeNames[m], rw, rh, w, h, m_jitter_phases);
    else
        LOG_GPU(INFO, "Upscaler: %s at %ux%u (native anti-aliasing)", m_upscaler->Name().c_str(), w, h);
}

// Render size for a scale of the mode's size (dynamic resolution), at least the upscaler's
// smallest; between frames.
void CommandProcessor::SetRenderScale(float scale)
{
    m_drs_scale = scale;
    const uint32_t w = RenderWidth(), h = RenderHeight();
    for (int i = 0; i < 2; i++)
        m_render_size[i] = std::clamp(uint32_t(std::lround(float(m_mode_render_size[i]) * scale)), std::max(1u, m_min_render_size[i]),
                                      m_mode_render_size[i]);
    m_scaled = m_render_size[0] != w || m_render_size[1] != h;
    const float r = float(w) / float(m_render_size[0]);
    m_jitter_phases = std::max(8u, uint32_t(std::ceil(8.0f * r * r - 0.01f)));
}

// At each swap, after UpdateUpscaler. Only scene frames (with the camera, so upscaled) are
// measured and changed; menus keep the size the last scene had.
void CommandProcessor::UpdateDynamicResolution()
{
    if (m_upscaler == nullptr || m_mode_render_size[0] == 0)
        return;
    const float fps = Port::Config::Get().dynamic_res_fps;
    const float min_scale = std::max(float(m_min_render_size[0]) / float(m_mode_render_size[0]),
                                     float(m_min_render_size[1]) / float(m_mode_render_size[1]));
    if (fps != m_drs_target)
    {
        m_drs_target = fps;
        if (fps <= 0.0f)
            LOG_GPU(INFO, "Dynamic resolution: off");
        else if (min_scale >= 1.0f)
            LOG_GPU(INFO, "Dynamic resolution: %g fps target, but %s takes only %ux%u in this mode; the size stays", double(fps),
                    m_upscaler->Name().c_str(), m_mode_render_size[0], m_mode_render_size[1]);
        else
            LOG_GPU(INFO, "Dynamic resolution: %g fps target, render size from %ux%u down to %ux%u", double(fps), m_mode_render_size[0],
                    m_mode_render_size[1], std::max(m_min_render_size[0], uint32_t(std::lround(float(m_mode_render_size[0]) * min_scale))),
                    std::max(m_min_render_size[1], uint32_t(std::lround(float(m_mode_render_size[1]) * min_scale))));
    }
    if (fps <= 0.0f || min_scale >= 1.0f)
    {
        if (m_drs_scale != 1.0f)
            SetRenderScale(1.0f);
        return;
    }
    const float gpu = m_device->GpuFrameMs();
    if (!m_jittered || gpu <= 0.0f)
        return;
    m_drs_gpu_ms = m_drs_gpu_ms <= 0.0f ? gpu : m_drs_gpu_ms * 0.9f + gpu * 0.1f;
    if (++m_drs_frames < kDrsInterval)
        return;
    // GPU time taken as proportional to the pixels drawn (scale squared), which overstates the
    // gain (post-processing and the HUD stay at full size), so it is approached step by step:
    // down while over the budget, up only while the estimate for the larger size stays under
    // 85% of it (no flapping between two sizes).
    const float budget = 0.9f * 1000.0f / fps;
    const float wanted = m_drs_scale * std::sqrt(budget / m_drs_gpu_ms);
    float scale = std::clamp(std::floor(wanted / kDrsStep + 1e-3f) * kDrsStep, min_scale, 1.0f);
    if (std::fabs(scale - m_drs_scale) < 0.5f * kDrsStep)
        return;
    if (scale > m_drs_scale)
    {
        scale = std::min(1.0f, m_drs_scale + kDrsStep);
        if (m_drs_gpu_ms * (scale * scale) / (m_drs_scale * m_drs_scale) > 0.85f * budget)
            return;
    }
    const uint32_t old_w = m_render_size[0], old_h = m_render_size[1];
    SetRenderScale(scale);
    m_drs_frames = 0;
    if (m_drs_changes++ < 20 || m_drs_changes % 100 == 0)
        LOG_GPU(INFO, "Dynamic resolution: %ux%u -> %ux%u (GPU %.2f ms, budget %.2f ms for %g fps; change %u)", old_w, old_h,
                m_render_size[0], m_render_size[1], double(m_drs_gpu_ms), double(budget), double(fps), m_drs_changes);
}

// The scene texture is complete (its last tile resolved): export the scene buffers for this
// frame and upscale into the scene texture. Frames without a camera (menus) are left alone.
namespace
{
    // Depth of field: a 48-tap disc gather. Each pixel's blur radius is the strength (pixels
    // at 1080 lines, the blur at infinity) times |1 - focus / depth|, capped at twice that; a
    // tap counts where its own blur reaches this pixel, so a sharp subject does not smear onto
    // the background behind it.
    constexpr char kDepthOfFieldShader[] = R"HLSL(
cbuffer Constants : register(b0)
{
    uint4 g_Info;   // x: scene texture index, y: linear depth texture index, zw: scene size
    uint4 g_Depth;  // xy: linear depth size
    float4 g_Blur;  // x: strength in pixels, y: largest radius in pixels
};
Texture2D<float4> g_Textures[] : register(t0, space10);
RWTexture2D<float4> g_Output : register(u0);

float Depth(float2 p) // scene pixel to linear depth (world units)
{
    const int2 q = clamp(int2(p * float2(g_Depth.xy) / float2(g_Info.zw)), int2(0, 0), int2(g_Depth.xy) - 1);
    const float d = g_Textures[g_Info.y].Load(int3(q, 0)).r;
    return d > 0.0 ? min(d, 1e6) : 1e6;
}
float Radius(float depth, float focus)
{
    return min(g_Blur.x * abs(1.0 - focus / depth), g_Blur.y);
}
[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= g_Info.zw))
        return;
    const float2 centre = float2(g_Info.zw) * 0.5;
    float focus = 1e6;
    for (int y = -2; y <= 2; y++) // the nearest depth around the screen centre
        for (int x = -2; x <= 2; x++)
            focus = min(focus, Depth(centre + float2(x, y) * 4.0));
    const float2 p = float2(id.xy) + 0.5;
    const float r = Radius(Depth(p), focus);
    float4 sum = float4(g_Textures[g_Info.x].Load(int3(id.xy, 0)).rgb, 1.0);
    if (r >= 0.5)
    {
        const float golden = 2.39996323;
        for (int i = 1; i < 48; i++)
        {
            const float d = r * sqrt(float(i) / 47.0);
            const float a = float(i) * golden;
            const float2 s = p + d * float2(cos(a), sin(a));
            const int2 q = clamp(int2(s), int2(0, 0), int2(g_Info.zw) - 1);
            const float w = saturate(Radius(Depth(s), focus) - d + 1.0);
            sum += float4(g_Textures[g_Info.x].Load(int3(q, 0)).rgb * w, w);
        }
    }
    g_Output[id.xy] = float4(sum.rgb / sum.w, 1.0);
}
)HLSL";
}

void CommandProcessor::PhotoDepthOfField(Rhi::Texture& scene)
{
    float strength = 0;
    if (!Port::Photo::DepthOfField(strength) || m_dof_failed)
        return;
    // This frame's linear depth (exported once a frame; the upscaler may have done it already).
    m_scene.Export(m_last_swap + 1, m_jittered ? m_jitter : nullptr);
    Rhi::Texture* depth = m_scene.LinearDepth();
    if (m_scene.Exported() != m_last_swap + 1 || depth == nullptr)
    {
        LogOnce("Photo Mode: no depth for this frame; depth of field skipped");
        return;
    }
    const uint32_t w = scene.Width(), h = scene.Height();
    if (m_dof_pipeline == nullptr)
    {
        std::string error;
        m_dof_pipeline = m_device->CreateComputePipeline(kDepthOfFieldShader, "Photo Mode: depth of field", error);
        if (m_dof_pipeline == nullptr)
        {
            LOG_GPU(ERROR, "Photo Mode: the depth of field shader did not build:\n%s", error.c_str());
            m_dof_failed = true;
            return;
        }
    }
    if (m_dof_source == nullptr || m_dof_source->Width() != w || m_dof_source->Height() != h || m_dof_source->GetFormat() != scene.GetFormat())
    {
        Rhi::TextureDesc td;
        td.width = w;
        td.height = h;
        td.format = scene.GetFormat();
        td.name = "Photo Mode depth of field source";
        m_dof_source = m_device->CreateTexture(td);
        td.unordered_access = true;
        td.name = "Photo Mode depth of field output";
        m_dof_output = m_device->CreateTexture(td);
        if (m_dof_source == nullptr || m_dof_output == nullptr)
        {
            LOG_GPU(ERROR, "Photo Mode: depth of field textures could not be created");
            m_dof_source.reset(), m_dof_output.reset();
            m_dof_failed = true;
            return;
        }
    }
    Rhi::ScopedMarker marker(*m_device, "Photo Mode: depth of field");
    m_device->CopyTexture(*m_dof_source, 0, 0, scene, 0, 0, w, h);
    struct
    {
        uint32_t info[4];
        uint32_t depth[4];
        float blur[4];
    } c{};
    c.info[0] = m_device->TextureIndex(*m_dof_source, Rhi::Swizzle{});
    c.info[1] = m_device->TextureIndex(*depth, Rhi::Swizzle{});
    c.info[2] = w, c.info[3] = h;
    c.depth[0] = depth->Width(), c.depth[1] = depth->Height();
    c.blur[0] = strength * float(h) / 1080.0f;
    c.blur[1] = 2.0f * c.blur[0];
    Rhi::ComputeBindings bind;
    bind.constants = &c;
    bind.constants_size = sizeof(c);
    bind.output = m_dof_output.get();
    m_device->Dispatch(*m_dof_pipeline, bind, (w + 7) / 8, (h + 7) / 8, 1);
    m_device->CopyTexture(scene, 0, 0, *m_dof_output, 0, 0, w, h);
}

bool CommandProcessor::UpscaleScene(Rhi::Texture& scene, Rhi::Texture& input)
{
    if (!m_jittered || !m_scene.Export(m_last_swap + 1, m_jitter))
        return false;
    if (Rhi::Texture* depth = m_scene.DeviceDepth(); depth == nullptr || depth->Width() != input.Width() || depth->Height() != input.Height())
    {
        LogOnce("Upscaler: the scene depth is not at the scene's render size; frame not upscaled");
        return false;
    }
    if (m_upscaled == nullptr || m_upscaled->Width() != scene.Width() || m_upscaled->Height() != scene.Height() ||
        m_upscaled->GetFormat() != scene.GetFormat())
    {
        Rhi::TextureDesc td;
        td.width = scene.Width();
        td.height = scene.Height();
        td.format = scene.GetFormat();
        td.unordered_access = true;
        td.name = "upscaled scene";
        m_upscaled = m_device->CreateTexture(td);
        m_upscaler_reset = true;
        if (m_upscaled == nullptr)
            return false;
    }
    const auto now = std::chrono::steady_clock::now();
    Rhi::UpscaleParams p;
    p.colour = &input;
    p.depth = m_scene.DeviceDepth();
    p.motion = m_scene.MotionVectors();
    p.output = m_upscaled.get();
    p.render_width = input.Width();
    p.render_height = input.Height();
    p.jitter[0] = m_jitter[0];
    p.jitter[1] = m_jitter[1];
    p.frame_ms = m_upscaled_frames == 0 ? 16.7f : std::chrono::duration<float, std::milli>(now - m_last_upscale).count();
    p.near_plane = m_scene.NearPlane();
    p.fov_y = m_scene.FovY();
    p.reset = m_upscaler_reset || !m_scene.HasHistory();
    p.camera = &m_scene.Camera();
    p.frame = m_last_swap + 1;
    if (m_upscaler->RayReconstruction())
    {
        RayReconstructionGuides guides;
        if (m_observer == nullptr || !m_observer->GetRayReconstructionGuides(input.Width(), input.Height(), guides))
        {
            LogOnce("Upscaler: DLSS Ray Reconstruction has no guides for this frame (no ray-traced GI drawn); frame not upscaled");
            return false;
        }
        p.diffuse_albedo = guides.diffuse_albedo;
        p.specular_albedo = guides.specular_albedo;
        p.normal_roughness = guides.normal_roughness;
        p.specular_hit_distance = guides.specular_hit_distance;
    }
    m_last_upscale = now;
    if (!m_upscaler->Dispatch(p))
        return false;
    // At native resolution the input is the scene texture itself: keep its alpha (the glow,
    // below) in a copy before the upscaled colour is written over it. Without it, DLSS Ray
    // Reconstruction's DLAA turned Rock Bottom into a white haze.
    Rhi::Texture* alpha_source = &input;
    if (&input == &scene)
    {
        if (m_upscale_alpha == nullptr || m_upscale_alpha->Width() != scene.Width() || m_upscale_alpha->Height() != scene.Height() ||
            m_upscale_alpha->GetFormat() != scene.GetFormat())
        {
            Rhi::TextureDesc td;
            td.width = scene.Width();
            td.height = scene.Height();
            td.format = scene.GetFormat();
            td.name = "scene before upscaling (its alpha)";
            m_upscale_alpha = m_device->CreateTexture(td);
        }
        if (m_upscale_alpha == nullptr)
            return false;
        m_device->CopyTexture(*m_upscale_alpha, 0, 0, scene, 0, 0, scene.Width(), scene.Height());
        alpha_source = m_upscale_alpha.get();
    }
    m_device->CopyTexture(scene, 0, 0, *m_upscaled, 0, 0, scene.Width(), scene.Height());
    // The upscalers' output alpha is not the scene's: FSR and XeSS write 1. Condemned 2 keeps
    // its glow in the scene colour's alpha (written by the per-tile glow passes, read by the
    // bloom downsample, pixel shader F119.., from the scene texture): at 1 the whole picture
    // bloomed into a white haze. The scene's alpha is stretched from the render size instead.
    Stretch(scene, Rhi::Rect{0, 0, int32_t(scene.Width()), int32_t(scene.Height())}, *alpha_source,
            Rhi::Rect{0, 0, int32_t(input.Width()), int32_t(input.Height())}, true);
    m_upscaler_reset = false;
    if (m_upscaled_frames++ == 0)
        LOG_GPU(INFO, "Upscaler: first upscaled frame (VdSwap #%llu)", static_cast<unsigned long long>(m_last_swap + 1));
    return true;
}

// Depth resolve: the eDRAM depth-stencil word (24-bit unorm depth in bits 8-31, stencil in
// bits 0-7, see ClearAfterResolve) written to an 8_8_8_8 texture with red in bits 0-7, by a
// pass over the rectangle reading the logical depth target. The stencil byte comes from a copy
// of the target's stencil (Rhi::Device::CopyStencil, R8_UNORM), made before the pass.
// The same pass writes the depth (the 24-bit value as unorm) to `depth_target` (R32_FLOAT),
// which k_24_8 fetches of the copy sample (BindTexture).
void CommandProcessor::PackDepth(Rhi::Texture& target, Rhi::Texture& depth_target, const Rhi::Rect& rect, float scale_x, float scale_y)
{
    if (m_depth_pack == nullptr && !m_depth_pack_failed)
    {
        static const char kVertex[] = R"HLSL(
float4 main(uint id : SV_VertexID) : SV_Position
{
    float2 uv = float2((id << 1) & 2, id & 2);
    return float4(uv * float2(2, -2) + float2(-1, 1), 0, 1);
}
)HLSL";
        static const char kPixel[] = R"HLSL(
cbuffer SharedConstants : register(b2, space4) { uint g_Depth; float2 g_Scale; uint g_Stencil; uint g_Float; };
Texture2D<float4> g_Textures[] : register(t0, space0);
struct Out { float4 packed : SV_Target0; float depth : SV_Target1; };
Out main(float4 pos : SV_Position)
{
    // g_Scale: depth pixels per target pixel (below 1 for a scene drawn at a lower resolution).
    int3 at = int3(pos.xy * g_Scale, 0);
    float depth = saturate(g_Textures[g_Depth].Load(at).r);
    uint d24 = uint(round(depth * 16777215.0));
    if (g_Float != 0) // D24FS8: 4 exponent and 20 mantissa bits (Xenia, xenos.cc Float32To20e4)
    {
        uint bits = asuint(depth);
        d24 = bits < 0x38800000 ? (((bits & 0x7FFFFF) | 0x800000) >> min(113 - (bits >> 23), 24)) >> 3 : ((bits - 0x38000000) >> 3) & 0xFFFFFF;
    }
    uint stencil = uint(round(g_Textures[g_Stencil].Load(at).r * 255.0));
    Out o;
    o.packed = float4(stencil, d24 & 0xFF, (d24 >> 8) & 0xFF, d24 >> 16) / 255.0;
    // The float format is kept whole: this title's scene has reversed depth, whose far values are too
    // small for 24-bit steps (shadows were striped).
    o.depth = g_Float != 0 ? depth : float(d24) / 16777215.0;
    return o;
}
)HLSL";
        std::vector<uint8_t> vs, ps;
        std::string error;
        Rhi::PipelineDesc desc;
        desc.vertex_shader = &vs;
        desc.pixel_shader = &ps;
        desc.second_format = Rhi::Format::R32_FLOAT;
        if (m_device->CompileShader(kVertex, false, vs, error) && m_device->CompileShader(kPixel, true, ps, error))
            m_depth_pack = m_device->CreatePipeline(desc);
        else
            LOG_GPU(ERROR, "Depth resolve shader compilation failed:\n%s", error.c_str());
        m_depth_pack_failed = m_depth_pack == nullptr;
    }
    if (m_depth_pack == nullptr)
        return; // logged above
    if (m_stencil_copy == nullptr || m_stencil_copy->Width() != m_depth->Width() || m_stencil_copy->Height() != m_depth->Height())
    {
        Rhi::TextureDesc td;
        td.width = m_depth->Width();
        td.height = m_depth->Height();
        td.format = Rhi::Format::R8_UNORM;
        td.name = "eDRAM stencil (depth resolve copy)";
        m_stencil_copy = m_device->CreateTexture(td);
        if (m_stencil_copy == nullptr)
        {
            LOG_GPU(ERROR, "Depth resolve: the %ux%u stencil copy could not be made", td.width, td.height);
            return;
        }
    }
    {
        Rhi::ScopedMarker marker(*m_device, "Depth resolve: copy the stencil");
        m_device->CopyStencil(*m_stencil_copy, *m_depth);
    }
    // RB_DEPTH_INFO bit 16: D24FS8.
    uint32_t shared[8] = {m_device->TextureIndex(*m_depth, Rhi::Swizzle{}), 0, 0, m_device->TextureIndex(*m_stencil_copy, Rhi::Swizzle{}), (R(Reg::RB_DEPTH_INFO) >> 16) & 1};
    memcpy(&shared[1], &scale_x, 4);
    memcpy(&shared[2], &scale_y, 4);
    m_device->SetRenderTargets(target, depth_target, nullptr);
    m_device->SetViewport(0.0f, 0.0f, float(target.Width()), float(target.Height()));
    m_device->SetScissor(rect.left, rect.top, std::min(rect.right, int32_t(target.Width())), std::min(rect.bottom, int32_t(target.Height())));
    m_device->SetPipeline(*m_depth_pack);
    m_device->SetConstants(Rhi::ConstantBlock::Vertex, shared, sizeof(shared));
    m_device->SetConstants(Rhi::ConstantBlock::Pixel, shared, sizeof(shared));
    m_device->SetConstants(Rhi::ConstantBlock::Shared, shared, sizeof(shared));
    m_device->Draw(3);
}

// Bilinear stretch by a pass over target_rect: target pixel centre t maps to source position
// (t - target origin) * (source size / target size) + source origin, its four texels read with
// Load (no sampler) and clamped to source_rect.
void CommandProcessor::Stretch(Rhi::Texture& target, const Rhi::Rect& target_rect, Rhi::Texture& source, const Rhi::Rect& source_rect,
                               bool alpha_only, float scale, bool clamp)
{
    if (target_rect.right <= target_rect.left || target_rect.bottom <= target_rect.top || source_rect.right <= source_rect.left ||
        source_rect.bottom <= source_rect.top)
        return; // VERIFIED_NOOP: an empty rectangle copies nothing.
    // (Its pass is made for each target format.)
    std::unique_ptr<Rhi::Pipeline>& pipeline = m_stretch[{target.GetFormat(), alpha_only}];
    if (pipeline == nullptr && !m_stretch_failed)
    {
        static const char kVertex[] = R"HLSL(
float4 main(uint id : SV_VertexID) : SV_Position
{
    float2 uv = float2((id << 1) & 2, id & 2);
    return float4(uv * float2(2, -2) + float2(-1, 1), 0, 1);
}
)HLSL";
        static const char kPixel[] = R"HLSL(
cbuffer StretchConstants : register(b1, space4)
{
    float4 g_Map;   // source position = target position * xy + zw
    float4 g_Clamp; // source texel centres: left, top, right, bottom
    float2 g_Scale; // the colour's factor; 1: clamped to 0-1
};
cbuffer SharedConstants : register(b2, space4) { uint g_Source; };
Texture2D<float4> g_Textures[] : register(t0, space0);
float4 main(float4 pos : SV_Position) : SV_Target
{
    float2 p = clamp(pos.xy * g_Map.xy + g_Map.zw - 0.5, g_Clamp.xy, g_Clamp.zw);
    int2 i = int2(floor(p));
    float2 f = p - float2(i);
    int2 j = min(i + 1, int2(g_Clamp.zw));
    Texture2D<float4> t = g_Textures[g_Source];
    float4 a = lerp(t.Load(int3(i, 0)), t.Load(int3(j.x, i.y, 0)), f.x);
    float4 b = lerp(t.Load(int3(i.x, j.y, 0)), t.Load(int3(j, 0)), f.x);
    float4 c = lerp(a, b, f.y) * g_Scale.x;
    return g_Scale.y != 0 ? saturate(c) : c;
}
)HLSL";
        std::vector<uint8_t> vs, ps;
        std::string error;
        Rhi::PipelineDesc desc;
        desc.vertex_shader = &vs;
        desc.pixel_shader = &ps;
        if (m_device->CompileShader(kVertex, false, vs, error) && m_device->CompileShader(kPixel, true, ps, error))
        {
            desc.color_format = target.GetFormat();
            if (alpha_only)
                desc.write_mask = 0x8;
            pipeline = m_device->CreatePipeline(desc);
        }
        else
            LOG_GPU(ERROR, "Stretch shader compilation failed:\n%s", error.c_str());
        m_stretch_failed = pipeline == nullptr;
    }
    if (pipeline == nullptr)
        return; // logged above
    const float sx = float(source_rect.right - source_rect.left) / float(target_rect.right - target_rect.left);
    const float sy = float(source_rect.bottom - source_rect.top) / float(target_rect.bottom - target_rect.top);
    const float constants[12] = {sx, sy, float(source_rect.left) - float(target_rect.left) * sx, float(source_rect.top) - float(target_rect.top) * sy,
                                float(source_rect.left), float(source_rect.top), float(source_rect.right - 1), float(source_rect.bottom - 1),
                                 scale, clamp ? 1.0f : 0.0f};
    const uint32_t shared[4] = {m_device->TextureIndex(source, Rhi::Swizzle{}), 0, 0, 0};
    Rhi::ScopedMarker marker(*m_device, "Stretch to the logical size");
    m_device->SetRenderTarget(target, nullptr);
    m_device->SetViewport(0.0f, 0.0f, float(target.Width()), float(target.Height()));
    m_device->SetScissor(target_rect.left, target_rect.top, std::min(target_rect.right, int32_t(target.Width())),
                         std::min(target_rect.bottom, int32_t(target.Height())));
    m_device->SetPipeline(*pipeline);
    m_device->SetConstants(Rhi::ConstantBlock::Vertex, constants, sizeof(constants));
    m_device->SetConstants(Rhi::ConstantBlock::Pixel, constants, sizeof(constants));
    m_device->SetConstants(Rhi::ConstantBlock::Shared, shared, sizeof(shared));
    m_device->Draw(3);
}

// RB_COPY_CONTROL color_clear_enable (bit 8) / depth_clear_enable (bit 9): after the copy the
// resolved eDRAM rectangle is filled with RB_COLOR_CLEAR / RB_DEPTH_CLEAR. Both hold the raw
// 32-bit eDRAM value: for 8_8_8_8 colour, red in bits 0-7; for depth, depth in bits 8-31 and
// stencil in bits 0-7, the depth being 24-bit unorm (RB_DEPTH_INFO bit 16 = 0) or 20e4 float
// (bit 16 = 1). Packing as in Xenia's render target transfer shaders
// (d3d12_render_target_cache.cc).
void CommandProcessor::ClearAfterResolve(uint32_t copy_control, const Rhi::Rect& rect)
{
    using namespace Reg;
    Rhi::ScopedMarker marker(*m_device, "Clear after a resolve");
    if ((copy_control & 0x100) != 0)
    {
        float rgba[4];
        UnpackColour(R(RB_COLOR_CLEAR), (R(RB_COLOR_INFO) >> 16) & 0xF, rgba);
        if ((copy_control & 7) == 1) // the target the copy was from, as Xenia
        {
            if (m_rt1 != nullptr)
                m_device->ClearTexture(*m_rt1, rgba, &rect);
        }
        else
            m_device->ClearTexture(*m_rt, rgba, &rect);
        if (m_own_surface) // the same eDRAM as the surfaces drawn next, which rely on this clear
            if (const auto other = m_parked_rt.find({0, m_rt_key.base, m_rt_key.hdr}); other != m_parked_rt.end() && other->second != nullptr)
                m_device->ClearTexture(*other->second, rgba);
    }
    if ((copy_control & 0x300) != 0 && m_object_motion_rt != nullptr && !m_own_surface)
    {
        const float none[4] = {0, 0, 0, 0};
        m_device->ClearTexture(*m_object_motion_rt, none, &rect);
    }
    if ((copy_control & 0x200) != 0)
    {
        const uint32_t v = R(RB_DEPTH_CLEAR), d24 = v >> 8;
        float depth;
        if ((R(RB_DEPTH_INFO) >> 16) & 1)
        {
            // 20e4: 4-bit exponent (bias 15), 20-bit mantissa; exponent 0 is denormal.
            const uint32_t e = d24 >> 20, m = d24 & 0xFFFFF;
            depth = e == 0 ? std::ldexp(float(m), -34) : std::ldexp(1.0f + float(m) / 1048576.0f, int(e) - 15);
        }
        else
            depth = float(d24) / 16777215.0f;
        m_device->ClearDepth(*m_depth, std::min(depth, 1.0f), uint8_t(v & 0xFF), &rect);
        if (m_own_surface)
            if (const auto other = m_parked_depth.find({0, m_depth_key.base, false}); other != m_parked_depth.end() && other->second != nullptr)
                m_device->ClearDepth(*other->second, std::min(depth, 1.0f), uint8_t(v & 0xFF));
    }
}

// The colour and depth targets of the registers' surface. eDRAM is one 10 MB memory; the title keeps
// several surfaces in it at once (its 1280x720 scene's depth at tile 0x000 and a half-size one at
// 0x5A0, colour at 0x2D0 and 0x658), so each base address has a host texture, and so has each kind
// of colour format: 8_8_8_8, or 16-bit float for the rest (2_10_10_10_FLOAT, the scene's; 32_FLOAT;
// 16_16_FLOAT). m_rt and m_depth are the selected ones, the others are parked. A target the draw does
// not use stays selected, so state left over from another surface makes no texture.
bool CommandProcessor::EnsureTargets()
{
    using namespace Reg;
    const uint32_t pitch = R(RB_SURFACE_INFO) & 0x3FFF;
    // A surface that is not the screen's width and is wider than the logical target, or could be
    // taller (no register holds a surface's height; a square one is allowed for), gets a texture of
    // its own size (the menu's 1040-pixel surface).
    // Its rows are counted in samples: D3D clears the 800-pixel shadow maps through a 400-pixel 4xMSAA
    // view (surface 06420190; SurfaceViewScale scales the rectangle), and by its pitch alone that clear
    // went to the scene's target and left pieces of the last light's shadow map.
    const uint32_t row = SurfaceRow();
    const uint32_t own = row != kTitleWidth && row > std::min(kTitleWidth, kTitleHeight) ? row : 0;
    const uint32_t mode = R(RB_MODECONTROL) & 7, copy = R(RB_COPY_CONTROL), depth_control = R(RB_DEPTHCONTROL);
    const bool resolve = mode == 6;
    const bool uses_colour = resolve ? (copy & 7) != 4 || (copy & 0x100) != 0 : mode == 4 && (R(RB_COLOR_MASK) & 0xF) != 0;
    const bool uses_depth = resolve ? (copy & 7) == 4 || (copy & 0x200) != 0 : (depth_control & 3) != 0;
    const uint32_t colour_info = R(RB_COLOR_INFO), depth_info = R(RB_DEPTH_INFO);
    const TargetKey colour{own, colour_info & 0xFFF, ((colour_info >> 16) & 0xF) > 1};
    const TargetKey depth{own, depth_info & 0xFFF, false};
    m_own_surface = own != 0;
    if (uses_colour && !resolve)
        m_colour_drawn.insert(colour);
    if (m_rt == nullptr || (colour != m_rt_key && (uses_colour || colour.own != m_rt_key.own)))
    {
        if (m_rt != nullptr)
            m_parked_rt[m_rt_key] = std::move(m_rt);
        m_rt = std::move(m_parked_rt[colour]);
        m_rt_key = colour;
        if (m_rt == nullptr)
        {
            Rhi::TextureDesc td;
            td.width = own != 0 ? own : RenderWidth();
            td.height = own != 0 ? own : RenderHeight();
            td.format = colour.hdr ? Rhi::Format::R16G16B16A16_FLOAT : Rhi::Format::R8G8B8A8_UNORM;
            td.render_target = true;
            td.name = "eDRAM colour"; // the title clears it to 0 (RB_COLOR_CLEAR), the optimized value
            m_rt = m_device->CreateTexture(td);
            if (m_rt == nullptr)
                return false;
            LOG_GPU(INFO, "Colour target: eDRAM base 0x%03X, pitch %u, %s, %ux%u", colour.base, pitch, colour.hdr ? "16-bit float" : "8_8_8_8",
                    td.width, td.height);
            Rhi::ScopedMarker marker(*m_device, "eDRAM colour: first clear");
            const float zero[4] = {0, 0, 0, 0}; // (eDRAM starts undefined on the console)
            m_device->ClearTexture(*m_rt, zero);
        }
    }
    if (m_depth == nullptr || (depth != m_depth_key && (uses_depth || depth.own != m_depth_key.own)))
    {
        if (m_depth != nullptr)
            m_parked_depth[m_depth_key] = std::move(m_depth);
        m_depth = std::move(m_parked_depth[depth]);
        m_depth_key = depth;
        if (m_depth == nullptr)
        {
            Rhi::TextureDesc td;
            td.width = own != 0 ? own : RenderWidth();
            td.height = own != 0 ? own : RenderHeight();
            td.format = Rhi::Format::D32_FLOAT_S8;
            td.depth_stencil = true;
            td.name = "eDRAM depth";
            m_depth = m_device->CreateTexture(td);
            if (m_depth == nullptr)
                return false;
            LOG_GPU(INFO, "Depth target: eDRAM base 0x%03X, pitch %u, %ux%u", depth.base, pitch, td.width, td.height);
            Rhi::ScopedMarker marker(*m_device, "eDRAM depth: first clear");
            m_device->ClearDepth(*m_depth, 1.0f, 0);
        }
    }
    if (m_object_motion && !m_object_motion_failed && m_object_motion_rt == nullptr)
    {
        Rhi::TextureDesc td;
        td.width = RenderWidth();
        td.height = RenderHeight();
        td.format = Rhi::Format::R16G16B16A16_FLOAT;
        td.render_target = true;
        td.name = "object motion (logical)";
        m_object_motion_rt = m_device->CreateTexture(td);
        if (m_object_motion_rt == nullptr)
        {
            m_object_motion_failed = true;
            LOG_GPU(ERROR, "Object motion: the %ux%u motion target could not be created; camera motion only", td.width, td.height);
        }
        else
        {
            Rhi::ScopedMarker marker(*m_device, "Object motion: first clear");
            const float none[4] = {0, 0, 0, 0};
            m_device->ClearTexture(*m_object_motion_rt, none);
        }
    }
    return true;
}

// The raw 32 bits of an eDRAM texel as a colour (Xenia, xenos.h ColorRenderTargetFormat).
void CommandProcessor::UnpackColour(uint32_t v, uint32_t format, float (&rgba)[4])
{
    auto float7e3 = [](uint32_t f) { // 3-bit exponent, 7-bit mantissa
        const uint32_t e = f >> 7, m = f & 0x7F;
        return e == 0 ? std::ldexp(float(m), -9) : std::ldexp(1.0f + float(m) / 128.0f, int(e) - 3);
    };
    switch (format)
    {
    case 2: case 3: case 10: case 12: // 2_10_10_10: as float (see Resolve: the unorm view of the scene's bits)
        for (uint32_t i = 0; i < 3; i++)
            rgba[i] = float7e3((v >> (10 * i)) & 0x3FF);
        rgba[3] = float(v >> 30) / 3.0f;
        return;
    case 14: // 32_FLOAT
        memcpy(&rgba[0], &v, 4);
        rgba[1] = rgba[2] = 0.0f, rgba[3] = 1.0f;
        return;
    case 0: case 1:
        for (uint32_t i = 0; i < 4; i++)
            rgba[i] = float((v >> (8 * i)) & 0xFF) / 255.0f;
        return;
    default:
        if (v != 0)
            LogOnce("Colour clear 0x%08X for render target format %u is not decoded: cleared to 0", v, format);
        rgba[0] = rgba[1] = rgba[2] = rgba[3] = 0.0f;
        return;
    }
}

// A colour clear written as depth. D3D clears the whole tiles of a colour surface with a rectangle on
// a 4xMSAA depth surface over the same eDRAM (four samples per pixel written, colour mask unused), e.g.
// draws 72-73 of a title screen frame: colour base 0x2D0 pitch 1040, depth base 0x2D0 pitch 520 4x,
// rectangle (-0.5,-0.5)-(479.5,359.5), z func ALWAYS, for a clear of (0,0)-(960,720); columns
// 960-1023, which are not a whole tile, are a colour rectangle. The colour is the 24-bit depth and the
// stencil reference as one word. Told from a real depth clear by the base: one the title has drawn colour at.
bool CommandProcessor::ClearColourThroughDepth(uint32_t prim, const Geometry& g)
{
    using namespace Reg;
    const uint32_t depth_info = R(RB_DEPTH_INFO), colour_info = R(RB_COLOR_INFO), control = R(RB_DEPTHCONTROL);
    if (prim != 0x08 || (R(RB_MODECONTROL) & 7) != 5 || (depth_info & 0xFFF) != (colour_info & 0xFFF) ||
        (control & 0x76) != 0x76) // z enabled, written, func ALWAYS
        return false;
    const uint32_t surface = R(RB_SURFACE_INFO), msaa = std::min((surface >> 16) & 3, 2u);
    const uint32_t kx = msaa == 2 ? 2 : 1, ky = msaa == 0 ? 1 : 2, pitch = (surface & 0x3FFF) * kx;
    const uint32_t own = pitch != kTitleWidth && pitch > std::min(kTitleWidth, kTitleHeight) ? pitch : 0;
    const TargetKey key{own, colour_info & 0xFFF, ((colour_info >> 16) & 0xF) > 1};
    if (m_colour_drawn.count(key) == 0)
        return false; // no colour there: a depth clear (the scene's, both bases 0x000)
    const auto parked = m_parked_rt.find(key);
    Rhi::Texture* target = m_rt != nullptr && m_rt_key == key ? m_rt.get() : parked != m_parked_rt.end() ? parked->second.get() : nullptr;
    if (target == nullptr)
        return false;
    const Rhi::VertexElement* position = nullptr;
    for (const auto& e : g.desc.elements)
        if (e.semantic_index == 0)
            position = &e;
    if (position == nullptr || position->format != Rhi::Format::R32G32B32_FLOAT || position->slot >= g.cpu_streams.size())
    {
        LogOnce("Colour clear through depth: the rectangle has no 3-float position");
        return false;
    }
    float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f, z = 0.0f;
    const std::vector<uint8_t>& vertices = g.cpu_streams[position->slot];
    for (size_t at = position->offset; at + 12 <= vertices.size(); at += g.cpu_strides[position->slot])
    {
        float p[3];
        memcpy(p, vertices.data() + at, 12);
        x0 = std::min(x0, p[0]), y0 = std::min(y0, p[1]), x1 = std::max(x1, p[0]), y1 = std::max(y1, p[1]), z = p[2];
    }
    const uint32_t d24 = uint32_t(std::lround(double(std::clamp(z, 0.0f, 1.0f)) * 16777215.0));
    float rgba[4];
    UnpackColour(d24 << 8 | (R(RB_STENCILREFMASK) & 0xFF), (colour_info >> 16) & 0xF, rgba);
    float sx = 1.0f, sy = 1.0f;
    if (own == 0 && pitch >= 640)
        sx = float(RenderWidth()) / float(kTitleWidth), sy = float(RenderHeight()) / float(kTitleHeight);
    Rhi::Rect rect = ToHost({int32_t(std::floor(x0 + 0.5f)) * int32_t(kx), int32_t(std::floor(y0 + 0.5f)) * int32_t(ky),
                             int32_t(std::floor(x1 + 0.5f)) * int32_t(kx), int32_t(std::floor(y1 + 0.5f)) * int32_t(ky)}, sx, sy);
    rect.left = std::max(rect.left, 0), rect.top = std::max(rect.top, 0);
    rect.right = std::min(rect.right, int32_t(target->Width())), rect.bottom = std::min(rect.bottom, int32_t(target->Height()));
    if (Tracing())
        LOG_GPU(INFO, "  colour clear through depth: base 0x%03X pitch %u (%d,%d)-(%d,%d) to (%g %g %g %g)", key.base, pitch, rect.left, rect.top,
                rect.right, rect.bottom, double(rgba[0]), double(rgba[1]), double(rgba[2]), double(rgba[3]));
    if (rect.right > rect.left && rect.bottom > rect.top)
    {
        Rhi::ScopedMarker marker(*m_device, "Colour clear through depth");
        m_device->ClearTexture(*target, rgba, &rect);
    }
    return true;
}

// RB_COLOR_MASK bits 4-7 with a pixel shader that exports colour 1: this title's bright pass
// (PS 50F521F71271A67B, RB_COLOR_MASK 000000FF) writes the small copy of the picture and, in
// target 1, the bright parts its bloom is blurred from; both are then resolved.
bool CommandProcessor::SecondTarget(const CompiledShader& ps, const Rhi::PipelineDesc& desc)
{
    const uint32_t mask = (R(Reg::RB_COLOR_MASK) >> 4) & 0xF;
    if (mask == 0 || desc.write_mask == 0 || !ps.translation.second_colour)
        return false;
    if (mask != 0xF || desc.blend || m_own_surface)
    {
        LogOnce("Colour target 1 written with mask %X, blend %u, own surface %u: not supported yet (target 0 only)", mask, unsigned(desc.blend),
                unsigned(m_own_surface));
        return false;
    }
    if (m_rt1 == nullptr)
    {
        Rhi::TextureDesc td;
        td.width = RenderWidth();
        td.height = RenderHeight();
        td.format = Rhi::Format::R8G8B8A8_UNORM;
        td.render_target = true;
        td.name = "eDRAM colour 1 (logical)";
        m_rt1 = m_device->CreateTexture(td);
        if (m_rt1 == nullptr)
            return false;
        const float zero[4] = {0, 0, 0, 0};
        m_device->ClearTexture(*m_rt1, zero);
        LOG_GPU(INFO, "Colour target 1: in use (pixel shader %016llX)", static_cast<unsigned long long>(m_ps));
    }
    return true;
}

uint32_t CommandProcessor::TargetWidth() const { return m_own_surface ? m_rt->Width() : kTitleWidth; }
uint32_t CommandProcessor::TargetHeight() const { return m_own_surface ? m_rt->Height() : kTitleHeight; }

void CommandProcessor::SurfaceScale(uint32_t pitch, float& kx, float& ky) const
{
    kx = ky = 1.0f;
    // This title's surfaces (the "Resolve target" and "Render target pitch" log lines): 1280 the
    // screen, 640 its half-size passes and the mirror; 320, 160 and 80 bloom, 280 the 256x256
    // cube map faces (read back through guest memory), 64 the exposure, which stay as they are.
    if (m_own_surface || pitch < 640)
        return;
    kx = float(RenderWidth()) / float(kTitleWidth);
    ky = float(RenderHeight()) / float(kTitleHeight);
}

Rhi::Rect CommandProcessor::ToHost(const Rhi::Rect& r, float kx, float ky)
{
    return {int32_t(std::lround(float(r.left) * kx)), int32_t(std::lround(float(r.top) * ky)), int32_t(std::lround(float(r.right) * kx)),
            int32_t(std::lround(float(r.bottom) * ky))};
}

// Ray-traced shadows (scene_capture.h, TraceQuery; docs/phase5-rt.md "Milestone 3"). Each light
// of the game that casts shadows is drawn as a group, all in the light's screen rectangle:
//   1. a quad with colour writes off, no depth test and stencil ALWAYS / REPLACE: the
//      rectangle's stencil becomes the reference value (RB_DEPTHCONTROL 0x00008701);
//   2. the shadow volumes: colour writes off, two-sided stencil (backface_enable) that
//      changes the stencil where a pixel is in shadow (0xE07C0793, 0x1871C793);
//   3. the light's draws, additive, where the stencil equals the reference (0x00700223).
// The volumes of world geometry carry the light's world position in vertex constant 4 (c0
// of the light's draws of world geometry), bit for bit the position in its parameter block
// (patches/scene_lights.cpp), which identifies the light. At the group's first volume, if its
// light is known, the volumes are replaced: the observer traces the rectangle's pixels toward
// the light and this writes reference + 1 to the stencil of those it does not reach. A group
// whose light is not found keeps the game's volumes.
bool CommandProcessor::RtShadowDraw(const Rhi::PipelineDesc& desc, uint32_t depth_control, uint8_t stencil_ref,
                                    const uint32_t* vs_constants, const Rhi::Rect& scissor, float width, float height)
{
    const bool colourless = desc.write_mask == 0 && desc.stencil_test;
    const bool backface = (depth_control & 0x80) != 0;
    if (colourless && !backface && !desc.depth_test && desc.front.func == Rhi::CompareFunc::Always &&
        desc.front.pass == Rhi::StencilOp::Replace)
    {
        // A new group: the last soft-shadowed light's draws are over (a group that keeps the
        // game's volumes may reuse its reference value).
        FlushShadowLight();
        m_shadow_group = {};
        m_shadow_group.active = true;
        m_shadow_group.ref = stencil_ref;
        return false;
    }
    if (!(colourless && backface))
    {
        m_shadow_group.active = false; // the volumes are over (or this is no shadow group)
        return false;
    }
    if (!m_shadow_group.active)
        return false;
    if (m_shadow_group.decided)
        return m_shadow_group.traced;
    m_shadow_group.decided = true;
    const uint64_t frame = m_last_swap + 1;
    if (m_shadow_lights_frame != frame)
    {
        m_shadow_lights_frame = frame;
        Video::GetSceneLights(frame, m_shadow_lights);
        m_shadow_camera = Video::GetSceneCamera(frame, m_shadow_camera_data) &&
                          SceneBuffers::ClipToEyeRelativeWorld(m_shadow_camera_data, m_shadow_clip_to_world);
    }
    const Video::SceneLight* light = nullptr;
    for (const Video::SceneLight& l : m_shadow_lights)
        if (l.type != Video::SceneLight::Type::Directional && l.inv_radius > 0.0f &&
            memcmp(&vs_constants[4 * 4], l.position, sizeof(l.position)) == 0)
        {
            light = &l;
            break;
        }
    // An object's volumes hold the light in the object's space (c4) and their object-to-clip
    // matrix in c0-c3 (rows; the world volumes' c0-c3 are the camera's world-to-clip, bit for
    // bit). The light's clip position, taken back to the world with the frame's camera, names
    // the light: the alley's object volumes give the dim blue point light at (-2796, -2406,
    // 1602) to within 0.1 unit.
    if (light == nullptr && m_shadow_camera)
    {
        float c4[4], c[4][4];
        memcpy(c4, &vs_constants[4 * 4], sizeof(c4));
        memcpy(c, vs_constants, sizeof(c));
        double clip[4], h[4];
        for (int r = 0; r < 4; r++)
            clip[r] = double(c[r][0]) * c4[0] + double(c[r][1]) * c4[1] + double(c[r][2]) * c4[2] + double(c[r][3]);
        for (int r = 0; r < 4; r++)
        {
            const float* m = &m_shadow_clip_to_world[r * 4];
            h[r] = m[0] * clip[0] + m[1] * clip[1] + m[2] * clip[2] + m[3] * clip[3];
        }
        if (h[3] != 0.0)
        {
            double best = 0.0;
            for (const Video::SceneLight& l : m_shadow_lights)
            {
                if (l.type == Video::SceneLight::Type::Directional || l.inv_radius <= 0.0f)
                    continue;
                double d2 = 0.0, size = 0.0;
                for (int i = 0; i < 3; i++)
                {
                    const double world = h[i] / h[3] + m_shadow_camera_data.eye[i];
                    d2 += (world - l.position[i]) * (world - l.position[i]);
                    size += double(l.position[i]) * l.position[i];
                }
                // Within 1 unit plus 0.05% of the distance from the origin (float rounding
                // through two projections).
                const double tolerance = 1.0 + 0.0005 * std::sqrt(size);
                if (d2 <= tolerance * tolerance && (light == nullptr || d2 < best))
                {
                    light = &l;
                    best = d2;
                }
            }
        }
        if (light != nullptr)
            m_shadow_object_groups++;
    }
    m_shadow_group.traced = light != nullptr && (m_rt_soft_shadows ? TraceShadowSoft(*light, scissor, m_shadow_group.ref, width, height)
                                                                    : TraceShadowStencil(*light, scissor, uint8_t(m_shadow_group.ref + 1), width, height));
    (m_shadow_group.traced ? m_shadow_traced : m_shadow_kept)++;
    if (((m_shadow_traced + m_shadow_kept) % 3000) == 1)
        LOG_GPU(INFO, "Ray-traced shadows: %llu light groups traced (%llu of them objects' volumes), %llu kept the game's "
                "shadow volumes (light %s)",
                static_cast<unsigned long long>(m_shadow_traced), static_cast<unsigned long long>(m_shadow_object_groups),
                static_cast<unsigned long long>(m_shadow_kept), light != nullptr ? "found" : "not found");
    return m_shadow_group.traced;
}

bool CommandProcessor::TraceShadowStencil(const Video::SceneLight& light, const Rhi::Rect& scissor, uint8_t value, float width,
                                          float height)
{
    if (m_shadow_stencil_failed || m_depth == nullptr || m_rt == nullptr)
        return false;
    if (m_shadow_stencil == nullptr)
    {
        // Full-screen triangle; pixels the mask marks as blocked keep their fragment, the rest
        // are discarded. No colour; the stencil becomes the reference where a fragment passes.
        static const char kVertex[] = R"HLSL(
float4 main(uint id : SV_VertexID) : SV_Position
{
    float2 uv = float2((id << 1) & 2, id & 2);
    return float4(uv * float2(2, -2) + float2(-1, 1), 0, 1);
}
)HLSL";
        static const char kPixel[] = R"HLSL(
cbuffer SharedConstants : register(b2, space4)
{
    uint g_Mask;
};
Texture2D<float4> g_Textures[] : register(t0, space0);
float4 main(float4 pos : SV_Position) : SV_Target
{
    if (g_Textures[g_Mask].Load(int3(pos.xy, 0)).r < 0.5)
        discard;
    return 0;
}
)HLSL";
        static std::vector<uint8_t> s_vs, s_ps; // the pipeline's bytecode (one pipeline per process)
        std::string error;
        if (!m_device->CompileShader(kVertex, false, s_vs, error) || !m_device->CompileShader(kPixel, true, s_ps, error))
        {
            LOG_GPU(ERROR, "Ray-traced shadows: stencil pass shader compilation failed:\n%s", error.c_str());
            m_shadow_stencil_failed = true;
            return false;
        }
        Rhi::PipelineDesc desc;
        desc.vertex_shader = &s_vs;
        desc.pixel_shader = &s_ps;
        desc.color_format = Rhi::Format::R8G8B8A8_UNORM;
        desc.write_mask = 0;
        desc.depth_format = Rhi::Format::D32_FLOAT_S8;
        desc.stencil_test = true;
        desc.front = desc.back = Rhi::StencilFace{Rhi::CompareFunc::Always, Rhi::StencilOp::Keep, Rhi::StencilOp::Keep,
                                                  Rhi::StencilOp::Replace};
        m_shadow_stencil = m_device->CreatePipeline(desc);
        if (m_shadow_stencil == nullptr)
        {
            m_shadow_stencil_failed = true;
            return false;
        }
    }
    TraceQuery query;
    query.light = light;
    if (!MakeTraceQuery(scissor, width, height, query))
        return false;
    Rhi::Texture* mask = m_observer->TraceShadows(query);
    if (mask == nullptr)
        return false;
    Rhi::ScopedMarker marker(*m_device, "Ray-traced shadows: stencil");
    const uint32_t shared[4] = {m_device->TextureIndex(*mask, Rhi::Swizzle{}), 0, 0, 0};
    m_device->SetRenderTarget(*m_rt, m_depth.get());
    m_device->SetViewport(0.0f, 0.0f, width, height);
    m_device->SetScissor(scissor.left, scissor.top, scissor.right, scissor.bottom);
    m_device->SetPipeline(*m_shadow_stencil);
    m_device->SetStencilRef(value);
    m_device->SetConstants(Rhi::ConstantBlock::Shared, shared, sizeof(shared));
    m_device->Draw(3);
    return true;
}

bool CommandProcessor::TraceShadowSoft(const Video::SceneLight& light, const Rhi::Rect& scissor, uint8_t ref, float width,
                                       float height, bool pass)
{
    FlushShadowLight(); // the previous group's, if its draws were the last thing drawn
    if (m_shadow_composite_failed || m_depth == nullptr || m_rt == nullptr)
        return false;
    if (m_shadow_composite == nullptr)
    {
        // Full-screen triangle: the frame before the light's draws and after them, blended by
        // the light's visibility (1 - the mask's red), written over the colour target.
        static const char kVertex[] = R"HLSL(
float4 main(uint id : SV_VertexID) : SV_Position
{
    float2 uv = float2((id << 1) & 2, id & 2);
    return float4(uv * float2(2, -2) + float2(-1, 1), 0, 1);
}
)HLSL";
        static const char kPixel[] = R"HLSL(
cbuffer SharedConstants : register(b2, space4)
{
    uint g_Before;
    uint g_After;
    uint g_Mask;
    uint g_Pad;
    int4 g_Traced; // the mask's rectangle: outside it the light is not blocked (as with the stencil)
};
Texture2D<float4> g_Textures[] : register(t0, space0);
float4 main(float4 pos : SV_Position) : SV_Target
{
    const int3 p = int3(pos.xy, 0);
    const bool traced = all(p.xy >= g_Traced.xy) && all(p.xy < g_Traced.zw);
    const float lit = traced ? saturate(1.0 - g_Textures[g_Mask].Load(p).r) : 1.0;
    return lerp(g_Textures[g_Before].Load(p), g_Textures[g_After].Load(p), lit);
}
)HLSL";
        static std::vector<uint8_t> s_vs, s_ps;
        std::string error;
        if (!m_device->CompileShader(kVertex, false, s_vs, error) || !m_device->CompileShader(kPixel, true, s_ps, error))
        {
            LOG_GPU(ERROR, "Soft shadows: composite shader compilation failed:\n%s", error.c_str());
            m_shadow_composite_failed = true;
            return false;
        }
        Rhi::PipelineDesc desc;
        desc.vertex_shader = &s_vs;
        desc.pixel_shader = &s_ps;
        desc.color_format = m_rt->GetFormat();
        desc.depth_format = Rhi::Format::D32_FLOAT_S8;
        m_shadow_composite = m_device->CreatePipeline(desc);
        if (m_shadow_composite == nullptr)
        {
            m_shadow_composite_failed = true;
            return false;
        }
    }
    if (m_light_before == nullptr || m_light_before->Width() != m_rt->Width() || m_light_before->Height() != m_rt->Height())
    {
        Rhi::TextureDesc td;
        td.width = m_rt->Width();
        td.height = m_rt->Height();
        td.format = m_rt->GetFormat();
        td.name = "Soft shadows: the frame before a light";
        m_light_before = m_device->CreateTexture(td);
        td.name = "Soft shadows: the frame after a light";
        m_light_after = m_device->CreateTexture(td);
        if (m_light_before == nullptr || m_light_after == nullptr)
        {
            m_shadow_composite_failed = true;
            return false;
        }
    }
    TraceQuery query;
    query.light = light;
    query.soft = !pass || m_rt_soft_shadows; // a light pass's group: hard shadows unless RtSoftShadows
    if (!MakeTraceQuery(scissor, width, height, query))
        return false;
    Rhi::Texture* mask = m_observer->TraceShadows(query);
    if (mask == nullptr)
        return false;
    // The ray-traced ambient light is applied at the first blended draw after the base pass,
    // which would be this light's first draw: apply it now, so that it is in the frame before
    // the light (and not weighed by the light's visibility).
    if ((m_rt_ao || m_rt_gi) && m_observer != nullptr)
        RtAoDraw(false, true, scissor, width, height);
    {
        Rhi::ScopedMarker marker(*m_device, "Ray-traced soft shadows: frame before the light");
        m_device->CopyTexture(*m_light_before, 0, 0, *m_rt, 0, 0, m_rt->Width(), m_rt->Height());
    }
    m_shadow_light = {};
    m_shadow_light.active = true;
    m_shadow_light.pass = pass;
    m_shadow_light.ref = ref;
    m_shadow_light.rect = scissor;
    m_shadow_light.mask = mask;
    m_shadow_light.width = width;
    m_shadow_light.height = height;
    m_soft_groups++;
    return true;
}

bool CommandProcessor::LightPassDraw(const Rhi::PipelineDesc& desc)
{
    return desc.blend && desc.src == Rhi::BlendFactor::One && desc.dst == Rhi::BlendFactor::One && desc.op == Rhi::BlendOp::Add &&
           desc.depth_test && !desc.depth_write && desc.write_mask != 0 && !desc.stencil_test;
}

void CommandProcessor::RtLightPassDraw(const Rhi::PipelineDesc& desc, const uint32_t* vs_constants, const Rhi::Rect& scissor,
                                       float width, float height)
{
    if (m_scene_resolved || !LightPassDraw(desc))
        return;
    const uint64_t frame = m_last_swap + 1;
    if (m_shadow_lights_frame != frame)
    {
        m_shadow_lights_frame = frame;
        Video::GetSceneLights(frame, m_shadow_lights);
        m_shadow_camera = Video::GetSceneCamera(frame, m_shadow_camera_data) &&
                          SceneBuffers::ClipToEyeRelativeWorld(m_shadow_camera_data, m_shadow_clip_to_world);
    }
    constexpr uint32_t kLightPos = 212; // k_vObjectSpaceLightPos for world geometry (traced in Rock Bottom)
    const Video::SceneLight* light = nullptr;
    for (const Video::SceneLight& l : m_shadow_lights)
        if (l.type != Video::SceneLight::Type::Directional && l.inv_radius > 0.0f &&
            memcmp(&vs_constants[4 * kLightPos], l.position, sizeof(l.position)) == 0)
        {
            light = &l;
            break;
        }
    if (light == nullptr)
    {
        // An object's draw (the light in its own space): it belongs to the group running, if any.
        if (!m_shadow_light.active)
            m_pass_unknown++;
        return;
    }
    const Rhi::Rect& t = m_shadow_light.rect;
    if (m_shadow_light.active && m_shadow_light.pass && memcmp(m_pass_light, light->position, sizeof(m_pass_light)) == 0 &&
        scissor.left >= t.left && scissor.top >= t.top && scissor.right <= t.right && scissor.bottom <= t.bottom)
        return; // the same light, the same tile
    if (!TraceShadowSoft(*light, scissor, 0, width, height, true))
        return;
    memcpy(m_pass_light, light->position, sizeof(m_pass_light));
    ShadowLightDraw(desc, 0, scissor); // this draw is the group's first
    if ((++m_pass_groups % 3000) == 1)
        LOG_GPU(INFO, "Ray-traced shadows: %llu light passes traced (%s, %s); %llu light draws before any known light",
                static_cast<unsigned long long>(m_pass_groups), m_rt_soft_shadows ? "soft" : "hard",
                light->type == Video::SceneLight::Type::Point ? "point light" : "projector",
                static_cast<unsigned long long>(m_pass_unknown));
}

bool CommandProcessor::ShadowLightDraw(const Rhi::PipelineDesc& desc, uint8_t stencil_ref, const Rhi::Rect& scissor)
{
    if (!m_shadow_light.active || desc.write_mask == 0)
        return false;
    if (m_shadow_light.pass ? !LightPassDraw(desc)
                            : (!desc.stencil_test || desc.front.func != Rhi::CompareFunc::Equal || stencil_ref != m_shadow_light.ref))
        return false;
    Rhi::Rect& d = m_shadow_light.drawn;
    if (m_shadow_light.draws++ == 0)
        d = scissor;
    else
        d = {std::min(d.left, scissor.left), std::min(d.top, scissor.top), std::max(d.right, scissor.right),
             std::max(d.bottom, scissor.bottom)};
    return true;
}

void CommandProcessor::FlushShadowLight()
{
    if (!m_shadow_light.active)
        return;
    m_shadow_light.active = false;
    if (m_shadow_light.draws == 0 || m_shadow_light.mask == nullptr || m_rt == nullptr)
        return;
    Rhi::ScopedMarker marker(*m_device, "Ray-traced soft shadows: light composite");
    const Rhi::Rect& t = m_shadow_light.rect;
    const Rhi::Rect& r = m_shadow_light.drawn;
    const uint32_t left = uint32_t(std::max(r.left, 0)), top = uint32_t(std::max(r.top, 0));
    const uint32_t right = std::min(uint32_t(std::max(r.right, 0)), m_rt->Width());
    const uint32_t bottom = std::min(uint32_t(std::max(r.bottom, 0)), m_rt->Height());
    if (right <= left || bottom <= top)
        return;
    m_device->CopyTexture(*m_light_after, left, top, *m_rt, left, top, right - left, bottom - top);
    const uint32_t shared[8] = {m_device->TextureIndex(*m_light_before, Rhi::Swizzle{}),
                                m_device->TextureIndex(*m_light_after, Rhi::Swizzle{}),
                                m_device->TextureIndex(*m_shadow_light.mask, Rhi::Swizzle{}),
                                0,
                                uint32_t(t.left),
                                uint32_t(t.top),
                                uint32_t(t.right),
                                uint32_t(t.bottom)};
    m_device->SetRenderTarget(*m_rt, m_depth.get());
    m_device->SetViewport(0.0f, 0.0f, m_shadow_light.width, m_shadow_light.height);
    m_device->SetScissor(r.left, r.top, r.right, r.bottom);
    m_device->SetPipeline(*m_shadow_composite);
    m_device->SetConstants(Rhi::ConstantBlock::Shared, shared, sizeof(shared));
    m_device->Draw(3);
    if ((m_soft_groups % 3000) == 1)
        LOG_GPU(INFO, "Soft shadows: %llu light groups composited (this one %u draws)", static_cast<unsigned long long>(m_soft_groups),
                m_shadow_light.draws);
}

bool CommandProcessor::RtReflectionsBound(float width, float height)
{
    const uint64_t frame = m_last_swap + 1;
    if (m_reflection_frame != frame)
    {
        m_reflection_frame = frame;
        m_reflection_ok = false;
        ReflectionQuery query;
        query.width = width;
        query.height = height;
        const bool queries = m_device->RasterRayQueries();
        const bool camera = queries && Video::GetSceneCamera(frame, query.camera) &&
                            SceneBuffers::ClipToEyeRelativeWorld(query.camera, query.clip_to_world);
        if (camera)
            m_reflection_ok = m_observer->ReflectionBindings(query, m_reflection_bindings);
        static uint64_t s_failed = 0;
        if (!m_reflection_ok && (s_failed++ % 600) == 0)
            LOG_GPU(INFO, "Ray-traced reflections: not bound this frame (%s)",
                    !queries ? "no ray queries in raster shaders" : !camera ? "no scene camera" : "no traced scene yet");
    }
    // Every such draw binds them again: the device starts each of its frames with none.
    if (m_reflection_ok)
        m_device->SetRasterRayBindings(&m_reflection_bindings);
    return m_reflection_ok;
}

bool CommandProcessor::MakeTraceQuery(const Rhi::Rect& rect, float width, float height, TraceQuery& query)
{
    query.rect = rect;
    if (m_depth == nullptr || !Video::GetSceneCamera(m_last_swap + 1, query.camera) ||
        !SceneBuffers::ClipToEyeRelativeWorld(query.camera, query.clip_to_world))
        return false;
    query.depth = m_scene.CopyDepthForShadows(*m_depth, rect, uint32_t(width), uint32_t(height), m_scene_depth_scale, m_scene_depth_offset);
    return query.depth != nullptr;
}

// Ray-traced sun shadows for the titles lit per draw from their constants (Big Bumpin', Sneak
// King, Pocketbike Racer: patches/<game>/scene_lights.cpp). Their sun is in each vertex's
// colour, with no shadow of its own (Big Bumpin' and Sneak King draw a blob or projected
// shadow under the characters), so once a tile's base pass is drawn (as the occlusion,
// RtAoDraw) the frame's first directional light is traced from every pixel (TraceShadows,
// hard) and the colour where it is blocked is scaled by 1 - the sun's share of a lit surface's
// light: measured from the draws whose constants hold
// the ambient light (LightRegisterLayout::ambient_register): the sun against all the draw's
// lights and the ambient. Surfaces facing away from the sun are left as they are.
void CommandProcessor::RtSunDraw(bool base_pass, bool blended, const Rhi::Rect& scissor, float width, float height)
{
    if (base_pass)
    {
        m_sun_pending = true;
        m_sun_rect = scissor;
        return;
    }
    if (!m_sun_pending || !blended || m_scene_resolved)
        return;
    m_sun_pending = false;
    const uint64_t frame = m_last_swap + 1;
    if (m_sun_done_frame != frame)
    {
        m_sun_done_frame = frame;
        m_sun_done.clear();
    }
    for (const Rhi::Rect& r : m_sun_done)
        if (r.left <= m_sun_rect.left && r.top <= m_sun_rect.top && r.right >= m_sun_rect.right && r.bottom >= m_sun_rect.bottom)
            return; // this tile has its shadows
    m_sun_done.push_back(m_sun_rect);
    if (m_sun_apply_failed || m_rt == nullptr)
        return;
    if (m_shadow_lights_frame != frame)
    {
        m_shadow_lights_frame = frame;
        Video::GetSceneLights(frame, m_shadow_lights);
        m_shadow_camera = Video::GetSceneCamera(frame, m_shadow_camera_data) &&
                          SceneBuffers::ClipToEyeRelativeWorld(m_shadow_camera_data, m_shadow_clip_to_world);
    }
    // This frame's lights are added at its end (CollectRegisterLights); the last frame's
    // stand in (the sun does not move).
    std::vector<Video::SceneLight> last;
    Video::GetSceneLights(m_last_swap, last);
    Video::SceneLight sun_light;
    const Video::SceneLight* sun = nullptr;
    for (const Video::SceneLight& l : m_shadow_lights.empty() ? last : m_shadow_lights)
        if (l.type == Video::SceneLight::Type::Directional)
        {
            sun_light = l;
            sun = &sun_light;
            break;
        }
    if (sun == nullptr)
        return;
    if (m_sun_apply == nullptr)
    {
        static const char kVertex[] = R"HLSL(
float4 main(uint id : SV_VertexID) : SV_Position
{
    float2 uv = float2((id << 1) & 2, id & 2);
    return float4(uv * float2(2, -2) + float2(-1, 1), 0, 1);
}
)HLSL";
        static const char kPixel[] = R"HLSL(
cbuffer SharedConstants : register(b2, space4)
{
    uint g_Mask, g_Pad0, g_Pad1, g_Pad2;
    float4 g_Share;
};
Texture2D<float4> g_Textures[] : register(t0, space0);
float4 main(float4 pos : SV_Position) : SV_Target
{
    const float blocked = saturate(g_Textures[g_Mask].Load(int3(int2(pos.xy), 0)).r);
    return float4(1.0 - g_Share.rgb * blocked, 1.0);
}
)HLSL";
        static std::vector<uint8_t> s_vs, s_ps;
        std::string error;
        if (!m_device->CompileShader(kVertex, false, s_vs, error) || !m_device->CompileShader(kPixel, true, s_ps, error))
        {
            LOG_GPU(ERROR, "Ray-traced sun shadows: shader compilation failed:\n%s", error.c_str());
            m_sun_apply_failed = true;
            return;
        }
        Rhi::PipelineDesc desc;
        desc.vertex_shader = &s_vs;
        desc.pixel_shader = &s_ps;
        desc.color_format = m_rt->GetFormat();
        desc.write_mask = 0x7; // RGB
        desc.blend = true;     // colour * (1 - share * blocked)
        desc.src = Rhi::BlendFactor::Zero;
        desc.dst = Rhi::BlendFactor::SrcColor;
        desc.src_alpha = Rhi::BlendFactor::Zero;
        desc.dst_alpha = Rhi::BlendFactor::One;
        desc.depth_format = Rhi::Format::D32_FLOAT_S8;
        if (!Video::ShadowMaterials().empty())
        {
            desc.stencil_test = true;
            desc.stencil_write_mask = 0;
            desc.front = desc.back = Rhi::StencilFace{Rhi::CompareFunc::Equal, Rhi::StencilOp::Keep, Rhi::StencilOp::Keep,
                                                      Rhi::StencilOp::Keep};
            m_sun_apply_material = m_device->CreatePipeline(desc);
            desc.front.func = desc.back.func = Rhi::CompareFunc::NotEqual;
        }
        m_sun_apply = m_device->CreatePipeline(desc);
        if (m_sun_apply == nullptr)
        {
            m_sun_apply_failed = true;
            return;
        }
    }
    TraceQuery query;
    query.light = *sun;
    // Soft (SIGMA) with RtSoftShadows: the sun as a disc of its angular size (TraceSoftShadows).
    query.soft = m_rt_soft_shadows;
    query.light_radius = 0.0f; // TraceShadows gives the sun its own
    if (!MakeTraceQuery(m_sun_rect, width, height, query))
        return;
    Rhi::Texture* mask = m_observer->TraceShadows(query);
    if (mask == nullptr)
        return;
    Rhi::ScopedMarker marker(*m_device, "Ray-traced sun shadows: apply");
    uint32_t shared[8] = {m_device->TextureIndex(*mask, Rhi::Swizzle{}), 0, 0, 0};
    // The share taken away where the sun is blocked: the sun's share
    // of the game's own light (measured, the title's estimate, or 0.55).
    const float share = m_sun_share > 0.0f             ? m_sun_share
                        : Video::SunShareDefault() > 0 ? Video::SunShareDefault()
                                                       : 0.55f;
    float shares[3] = {share, share, share};
    if (m_sun_share > 0.0f)
        memcpy(shares, m_sun_share_rgb, sizeof(shares));
    memcpy(&shared[4], shares, sizeof(shares));
    m_device->SetRenderTarget(*m_rt, m_depth.get());
    m_device->SetViewport(0.0f, 0.0f, width, height);
    m_device->SetScissor(m_sun_rect.left, m_sun_rect.top, m_sun_rect.right, m_sun_rect.bottom);
    m_device->SetPipeline(*m_sun_apply);
    m_device->SetStencilRef(kShadowMaterialStencil);
    m_device->SetConstants(Rhi::ConstantBlock::Shared, shared, sizeof(shared));
    m_device->Draw(3);
    if (m_sun_apply_material != nullptr)
    {
        const float own = 1.0f - Video::ShadowMaterialReflections();
        for (int i = 0; i < 3; i++)
            shares[i] = own * (1.0f - m_shadow_material_colour[i]);
        memcpy(&shared[4], shares, sizeof(shares));
        m_device->SetPipeline(*m_sun_apply_material);
        m_device->SetConstants(Rhi::ConstantBlock::Shared, shared, sizeof(shared));
        m_device->Draw(3);
    }
    if ((m_sun_passes++ % 600) == 0)
        LOG_GPU(INFO, "Ray-traced sun shadows: frame %llu, %s, rectangle %d,%d-%d,%d, direction (%.2f, %.2f, %.2f), strength %.0f%%",
                static_cast<unsigned long long>(frame), query.soft ? "soft (SIGMA)" : "hard", m_sun_rect.left, m_sun_rect.top,
                m_sun_rect.right, m_sun_rect.bottom, sun->direction[0], sun->direction[1], sun->direction[2], 100.0 * share);
}

void CommandProcessor::RtBandDraw(bool solid, bool blended, const Rhi::Rect& scissor, float width, float height)
{
    if (solid)
    {
        m_band_solid++;
        m_band_width = width, m_band_height = height;
    }
    else if (!blended || m_band_solid < m_band_solid_before)
        return;
    if (!solid && m_capture_built != m_last_swap + 1)
    {
        m_capture_built = m_last_swap + 1;
        BuildCapture(m_capture_built);
    }
    if (m_rt_ao || m_rt_gi)
        RtAoDraw(solid, blended, scissor, width, height);
    if (m_rt_shadows && !Video::LightRegisterLayouts().empty())
        RtSunDraw(solid, blended, scissor, width, height);
}

void CommandProcessor::RtBandEnd()
{
    if (m_band_solid == 0)
        return; // no scene drawn since the last resolve
    m_band_solid_before = 0;
    RtBandDraw(false, true, {}, m_band_width, m_band_height);
    m_band_solid_before = m_band_solid;
    m_band_solid = 0;
}

void CommandProcessor::RtAoDraw(bool base_pass, bool blended, const Rhi::Rect& scissor, float width, float height)
{
    if (base_pass)
    {
        m_ao_pending = true;
        m_ao_rect = scissor;
        return;
    }
    if (!m_ao_pending || !blended || m_scene_resolved)
        return;
    m_ao_pending = false;
    // Once per tile rectangle a frame. Condemned 2 goes back to opaque draws after a tile's
    // lights (a second round of objects with their own lights, after both tiles; a small view
    // before them): each return started another pass, which multiplied the whole tile by the
    // occlusion again and added the indirect light again (6 passes a frame in Rock Bottom).
    if (const uint64_t frame = m_last_swap + 1; m_ao_done_frame != frame)
    {
        m_ao_done_frame = frame;
        m_ao_done.clear();
    }
    // Skipped when at least half of it has had its pass (the second round's full-width
    // scissor covers both tiles; a small view's rectangle covers little of a tile).
    const Rhi::Rect& a = m_ao_rect;
    const int64_t area = int64_t(std::max(a.right - a.left, 0)) * std::max(a.bottom - a.top, 0);
    int64_t done = 0;
    for (const Rhi::Rect& r : m_ao_done)
        done += int64_t(std::max(std::min(a.right, r.right) - std::max(a.left, r.left), 0)) *
                std::max(std::min(a.bottom, r.bottom) - std::max(a.top, r.top), 0);
    if (area == 0 || 2 * done >= area)
        return;
    m_ao_done.push_back(a);
    if (m_ao_apply_failed || m_rt == nullptr)
        return;
    if (m_ao_apply == nullptr)
    {
        // Full-screen triangle; the colour target becomes colour * occlusion + indirect light
        // (SceneObserver::TraceAmbientOcclusion / TraceIndirect), each averaged over the pixel's
        // neighbours of a similar depth (the rays are few per pixel): the occlusion over 3x3,
        // the indirect light, which changes slowly over a surface, over 5x5. Not with DLSS Ray
        // Reconstruction (g_Raw), which denoises the frame and needs each pixel's own value:
        // averaged, a pixel's rare bright sample (a glowing surface found by one ray) became a
        // 5x5 square that it kept as detail.
        static const char kVertex[] = R"HLSL(
float4 main(uint id : SV_VertexID) : SV_Position
{
    float2 uv = float2((id << 1) & 2, id & 2);
    return float4(uv * float2(2, -2) + float2(-1, 1), 0, 1);
}
)HLSL";
        static const char kPixel[] = R"HLSL(
cbuffer SharedConstants : register(b2, space4)
{
    uint g_Ao, g_Depth, g_Width, g_Height;
    uint g_Raw;
    float g_LightScale; // the stored colour of light 1 (Video::SceneLightScale)
    uint g_Pad1, g_Pad2;
};
Texture2D<float4> g_Textures[] : register(t0, space0);
float4 main(float4 pos : SV_Position) : SV_Target
{
    const int2 p = int2(pos.xy), size = int2(g_Width, g_Height) - 1;
    if (g_Raw != 0)
        return g_Textures[g_Ao].Load(int3(p, 0)) * float4(g_LightScale.xxx, 1.0);
    const float d = g_Textures[g_Depth].Load(int3(p, 0)).r;
    float3 light = 0.0;
    float open = 0.0, near = 0.0, all = 0.0;
    for (int y = -2; y <= 2; y++)
        for (int x = -2; x <= 2; x++)
        {
            const int2 q = clamp(p + int2(x, y), int2(0, 0), size);
            const float dq = g_Textures[g_Depth].Load(int3(q, 0)).r;
            if (abs(dq - d) >= 0.0005)
                continue;
            const float4 s = g_Textures[g_Ao].Load(int3(q, 0));
            light += s.rgb;
            all += 1.0;
            if (abs(x) <= 1 && abs(y) <= 1)
            {
                open += s.a;
                near += 1.0;
            }
        }
    // The occlusion weakens the light of the sky, not the sun's or a lamp's (0.6 of the light).
    return float4(all > 0.0 ? g_LightScale * light / all : 0.0, near > 0.0 ? lerp(1.0, open / near, 0.6) : 1.0);
}
)HLSL";
        static std::vector<uint8_t> s_vs, s_ps; // the pipeline's bytecode (one pipeline per process)
        std::string error;
        if (!m_device->CompileShader(kVertex, false, s_vs, error) || !m_device->CompileShader(kPixel, true, s_ps, error))
        {
            LOG_GPU(ERROR, "Ray-traced ambient occlusion: shader compilation failed:\n%s", error.c_str());
            m_ao_apply_failed = true;
            return;
        }
        Rhi::PipelineDesc desc;
        desc.vertex_shader = &s_vs;
        desc.pixel_shader = &s_ps;
        desc.color_format = m_rt->GetFormat();
        desc.write_mask = 0x7; // RGB
        desc.blend = true;     // colour * occlusion + indirect light
        desc.src = Rhi::BlendFactor::One;
        desc.dst = Rhi::BlendFactor::SrcAlpha;
        desc.src_alpha = Rhi::BlendFactor::Zero;
        desc.dst_alpha = Rhi::BlendFactor::One;
        desc.depth_format = Rhi::Format::D32_FLOAT_S8;
        m_ao_apply = m_device->CreatePipeline(desc);
        if (m_ao_apply == nullptr)
        {
            m_ao_apply_failed = true;
            return;
        }
    }
    TraceQuery query;
    if (!MakeTraceQuery(m_ao_rect, width, height, query))
        return;
    query.guides = m_upscaler != nullptr && m_upscaler->RayReconstruction();
    query.ray_regeneration = !query.guides && m_upscaler != nullptr && Port::Config::Get().upscaler == Port::Config::Upscaler::Fsr &&
                             Port::Config::Get().rt_ray_regeneration;
    if (m_jittered)
    {
        query.jitter[0] = m_jitter[0];
        query.jitter[1] = m_jitter[1];
    }
    Rhi::Texture* ao = m_rt_gi ? m_observer->TraceIndirect(query, m_rt_ao) : m_observer->TraceAmbientOcclusion(query);
    if (ao == nullptr)
        return;
    Rhi::ScopedMarker marker(*m_device, m_rt_gi ? "Ray-traced global illumination: apply" : "Ray-traced ambient occlusion: apply");
    const uint32_t shared[8] = {m_device->TextureIndex(*ao, Rhi::Swizzle{}), m_device->TextureIndex(*query.depth, Rhi::Swizzle{}),
                                uint32_t(width), uint32_t(height), query.guides ? 1u : 0u, std::bit_cast<uint32_t>(Video::SceneLightScale()), 0, 0};
    m_device->SetRenderTarget(*m_rt, m_depth.get());
    m_device->SetViewport(0.0f, 0.0f, width, height);
    m_device->SetScissor(m_ao_rect.left, m_ao_rect.top, m_ao_rect.right, m_ao_rect.bottom);
    m_device->SetPipeline(*m_ao_apply);
    m_device->SetConstants(Rhi::ConstantBlock::Shared, shared, sizeof(shared));
    m_device->Draw(3);
}
