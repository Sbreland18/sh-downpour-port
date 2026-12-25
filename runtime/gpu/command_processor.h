#pragma once
// Rendering side of the Xenos command processor (Phase 2). The kernel's packet loop
// (kernel_video.cpp) keeps executing the packets with CPU-visible effects; this sink receives
// the rest: constants, shader microcode loads and draws.
//
// Constants are written to the register file, loaded shader microcode is identified (hash,
// and the shader container in the xex it came from), each draw's shaders are translated
// (XenosRecomp) and compiled by the RHI device, and draws and resolves are executed through
// the RHI (command_processor_draw.cpp) into one logical render target; the last resolved
// texture is the frame to present.

#include <bitset>
#include <set>

#include "kernel_video.h"
#include "log.h"
#include "button_glyphs.h"
#include "element_masks.h"
#include "port_config.h"
#include "material_overrides.h"
#include "rhi.h"
#include "scene_buffers.h"
#include "material_shader.h"
#include "scene_capture.h"
#include "worker_pool.h"
#include "xenos_shader.h"

#include <chrono>
#include <cstdint>
#include <functional>
#include <future>
#include <unordered_map>
#include <unordered_set>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

class CommandProcessor final : public Video::CommandSink
{
public:
    // device: compiles the translated shaders; nullptr skips translation.
    explicit CommandProcessor(Rhi::Device* device) : m_device(device), m_scene(device), m_masks(device) {}

    // Debugging aids. Log every draw's state for the first rames frames; write each
    // translated shader's HLSL to dump_dir (empty: none).
    // Log every draw of frames [first, first + frames).
    void SetDrawTrace(uint32_t frames, uint32_t first = 0) { m_trace_frames = frames, m_trace_first = first; }
    // Debugging: present the resolve target at this guest address instead of the last one.
    void SetShowResolve(uint32_t address) { m_show_resolve = address & 0x1FFFFFFF; }
    // Debugging: present the logical render target as it is after draw N of each frame (as
    // numbered by the draw trace) instead of the frame; 0 = off.
    void SetShowDraw(uint32_t draw) { m_show_draw = draw; }
    bool Tracing() const { return m_frames >= m_trace_first && m_frames - m_trace_first < m_trace_frames; }
    void SetShaderDumpDir(std::string dir) { m_shader_dump_dir = std::move(dir); }
    // PBR material overrides (material_overrides.h): from <mods_dir>\materials, used while
    // graphics.ini MaterialOverrides is on; dump_dir (--dump-textures) receives every texture.
    // direct_storage: read the replacements asynchronously (graphics.ini DirectStorage);
    // neural_textures: decode <identity>.ntc replacements on the GPU (graphics.ini NeuralTextures);
    // neural_bc7: and keep them as BC7, encoded on the GPU (graphics.ini NeuralTexturesBc7).
    void ConfigureMaterials(const std::filesystem::path& mods_dir, const std::filesystem::path& dump_dir, bool direct_storage,
                            bool neural_textures, bool neural_bc7)
    {
        m_materials.Configure(mods_dir, dump_dir);
        if (direct_storage && m_materials.HasOverrides() && m_device != nullptr)
            m_materials.SetStreamer(m_device->CreateFileStreamer());
        if (neural_textures && m_materials.NeuralFiles() > 0 && m_device != nullptr)
            m_device->PrepareNeuralTextures(neural_bc7);
        if (neural_textures && m_materials.HasOverrides() && m_device != nullptr)
            m_materials.SetNeuralDecoder(
                [device = m_device, neural_bc7](const std::vector<uint8_t>& file, MaterialOverrides::Image& out, std::string& error) {
                    Rhi::NeuralTextureImage image;
                    if (!device->DecodeNeuralTexture(file.data(), file.size(), neural_bc7, image, error))
                        return false;
                    out.width = image.width;
                    out.height = image.height;
                    out.format = image.bc7 ? Rhi::Format::BC7_UNORM : Rhi::Format::R8G8B8A8_UNORM;
                    out.row_pitch = image.bc7 ? image.width / 4 * 16 : image.width * 4;
                    out.data = std::move(image.texels);
                    if (image.bc7)
                        LOG_GPU(INFO, "Neural textures: %ux%u encoded to BC7 on the GPU (%.1f dB against the decode)", out.width,
                                out.height, image.bc7_psnr);
                    else if (neural_bc7)
                        LOG_GPU(INFO, "Neural textures: %ux%u kept as RGBA8 (BC7 needs sizes that are a multiple of 4)", out.width,
                                out.height);
                    return true;
                });
        if (m_materials.HasOverrides())
            LOG_GPU(INFO, "Material overrides: replacement textures read by %s%s", m_materials.StreamerName(),
                    !neural_textures ? "" : neural_bc7 ? "; .ntc files decoded on the GPU and kept as BC7 (NeuralTextures, NeuralTexturesBc7)"
                                                       : "; .ntc files decoded on the GPU (NeuralTextures)");
    }
    // Debugging (--scene-view): present a scene buffer (scene_buffers.h) instead of the frame.
    void SetSceneDebugView(SceneBuffers::DebugView view) { m_scene.SetDebugView(view); }
    // --scene-view masks (element_masks.h): the frame dimmed, the HUD red, the arms green.
    void SetMaskDebugView(bool on) { m_masks.SetDebugView(on); }
    // Sub-pixel camera jitter for temporal upscalers (see m_jitter below); also the runner's
    // --jitter, to check its cancellation in the scene buffers without an upscaler.
    void SetJitter(bool on) { m_jitter_on = on; }
    // Per-object motion vectors (on unless --no-object-motion; docs/phase4-modern.md
    // "Per-object motion vectors"). Only scene draws use them: with an upscaler or --jitter.
    void SetObjectMotion(bool on) { m_object_motion = on; }
    // Ray tracing (scene_capture.h): the observer gets each frame's scene geometry; nullptr
    // (the default) captures nothing.
    void SetSceneObserver(SceneObserver* observer) { m_observer = observer; }
    // Ray-traced shadows in place of the game's stencil shadow volumes (needs an observer;
    // Config::rt_shadows, docs/phase5-rt.md "Milestone 3").
    // Called between frames on this thread when a setting changed (Port::ConfigGeneration).
    void SetSettingsApplier(std::function<void()> applier)
    {
        m_settings_generation = Port::ConfigGeneration();
        m_settings_applier = std::move(applier);
    }
    void SetRtShadows(bool on) { m_rt_shadows = on; }
    // Soft ray-traced shadows (graphics.ini RtSoftShadows): the frame before a light's draws
    // and after them are blended by how much of the light each pixel sees.
    void SetRtSoftShadows(bool on) { m_rt_soft_shadows = on; }
    void SetRtReflections(bool on) { m_rt_reflections = on; }
    // Ray-traced ambient occlusion on the game's base pass (Config::rt_ao).
    void SetRtAo(bool on) { m_rt_ao = on; }
    // Ray-traced global illumination, added to the game's base pass (Config::rt_gi).
    void SetRtGi(bool on) { m_rt_gi = on; }

    // Index the shader containers in the loaded xex image (call after loading the title).
    void IndexImageShaders();

    void ExecutePacket(uint32_t opcode, const uint32_t* data, uint32_t count) override;
    // Vertex shaders are translated and compiled on worker threads as soon as their indirect
    // buffer is submitted, so the draws that need them wait less or not at all (a vertex
    // shader's translation does not depend on draw state). Pixel shaders are not: their
    // interpolator count is known only at the draw (most are built at launch instead,
    // shader_prebuild.h).
    void PrefetchShader(bool pixel, uint32_t guest, uint32_t dwords) override;

    // End of a frame (the swap packet): logs a summary for the first frames and when the
    // frame's draw/shader mix changes, then resets the per-frame counters.
    // The swap's front buffer (Video::SwapInfo::frontbuffer_physical): the resolve to that
    // address is the frame shown, rather than the frame's last resolve (a small target such as
    // a 1280x144 strip can be resolved after the front buffer). 0, or an address nothing was
    // resolved to: the last resolve, as before. Call before EndFrame.
    void SetSwapFrontBuffer(uint32_t physical);
    void EndFrame(uint64_t swap_index);

    // The texture the title last resolved its frame to (nullptr before the first resolve), or
    // the scene buffers debug view of the frame when one is shown.
    Rhi::Texture* FrontBuffer() const { return m_present != nullptr ? m_present : m_front; }
    // Linear depth, normals and motion vectors of the last frame with a 3D scene.
    const SceneBuffers& GetSceneBuffers() const { return m_scene; }

    struct Shader
    {
        uint64_t hash = 0;           // FNV-1a 64 of the microcode bytes
        uint32_t dwords = 0;
        bool pixel = false;
        uint32_t container = 0;      // guest address of the matching xex container, 0 if none
        uint32_t microcode_guest = 0; // where IM_LOAD read it (0: from the packet)
        int32_t emissive_register = -2; // pixel: EmissiveSources' named constant (-2 not looked up, -1 none)
        bool no_exec = false;        // vertex program with no control-flow EXEC (see HasNoExec)
        std::vector<uint32_t> microcode;
    };

    struct CompiledShader
    {
        bool ok = false;
        XenosShader::Translation translation;
        std::vector<uint8_t> bytecode;
        // CollectRegisterLights: reads the sun's registers (Video::LightRegisterLayout::Kind::Sun);
        // -1 not looked at yet.
        mutable int8_t reads_sun = -1;
        // Ray tracing: a pixel shader's material (material_shader.h), read when a draw with it is captured.
        mutable std::unique_ptr<MaterialShader> material;
    };

private:
    // Translated and compiled shader for the current microcode and draw state (cached by
    // microcode hash, interpolator count and position register).
    const CompiledShader& GetCompiledShader(bool pixel, uint64_t hash, uint32_t interpolators, uint32_t sv_pos);
    void DumpShader(bool pixel, uint64_t hash, uint32_t interpolators, uint32_t sv_pos, const std::string& hlsl) const;
    void TraceDraw(uint32_t opcode, const uint32_t* data, uint32_t count, uint32_t initiator,
                   const CompiledShader* vs);

    void LoadShader(bool pixel, const uint32_t* microcode, uint32_t dwords, uint32_t source);
    void SetConstant(const uint32_t* data, uint32_t count);
    void LoadAluConstant(const uint32_t* data, uint32_t count);
    void Draw(uint32_t opcode, const uint32_t* data, uint32_t count);

    // Draw execution (command_processor_draw.cpp).
    void ExecuteDraw(uint32_t opcode, const uint32_t* data, uint32_t count, uint32_t initiator, const CompiledShader& vs,
                     const CompiledShader& ps);
    void RenderDraw(uint32_t opcode, const uint32_t* data, uint32_t count, uint32_t initiator, const CompiledShader& vs,
                    const CompiledShader& ps);
    void Resolve(const CompiledShader& vs);
    void ClearAfterResolve(uint32_t copy_control, const Rhi::Rect& rect);
    // scale: render pixels per logical pixel of the depth read (1 unless the scene is drawn
    // at a lower render resolution, see m_scaled).
    void PackDepth(Rhi::Texture& target, Rhi::Texture& depth_target, const Rhi::Rect& rect, float scale_x = 1.0f, float scale_y = 1.0f);
    // Bilinear copy of source_rect of source into target_rect of target (a render target).
    void Stretch(Rhi::Texture& target, const Rhi::Rect& target_rect, Rhi::Texture& source, const Rhi::Rect& source_rect,
                 bool alpha_only = false, float scale = 1.0f, bool clamp = false);
    // Bytes [begin, end) of a vertex buffer (as far as the buffer goes), endian-swapped.
    bool ReadVertexBuffer(uint32_t fetch_constant, std::vector<uint8_t>& out, uint64_t begin = 0, uint64_t end = ~0ull);
    // Bindless index of the texture; kind: 0 2D, 1 3D, 2 cube (its slot group in the shared
    // constants: s{n}_Texture2D/3D/CubeDescriptorIndex).
    uint32_t BindTexture(uint32_t fetch_constant, uint32_t& sampler, uint32_t& kind);
    void LogOnce(const char* format, ...);
    static void ExpandPacked16(uint32_t format, std::vector<uint8_t>& texels);
    static bool OpaqueTexels(Rhi::Format host_format, uint32_t format, const std::vector<uint8_t>& texels);

    struct GuestBuffer
    {
        struct Chunk
        {
            uint64_t hash = 0;           // of the guest bytes last uploaded
            uint64_t sampled = 0;        // SampledHash of them (4 runs)
            uint64_t checked_frame = ~0ull, full_frame = 0;
            bool uploaded = false, dynamic = false; // dynamic: seen to change, checked on every use
            uint8_t steady = 0; // frames a small draw's chunk was hashed in full at every use without a change
        };
        std::unique_ptr<Rhi::Buffer> buffer;
        std::unique_ptr<Rhi::Texture> texture; // vertex elements read by index (PullVertices), instead of a buffer
        uint64_t texture_hash = 0;             // of the guest bytes in it
        std::vector<Chunk> chunks;
        uint32_t min_index = 0, max_index = 0; // index buffers
        uint64_t used_frame = 0;               // m_frames of the last draw that used it
    };
    // Unused cached guest buffers are dropped (EvictGuestBuffers): 300 frames idle (10 s at
    // 30 fps), checked every 60 frames.
    static constexpr uint64_t kGuestBufferIdleFrames = 300, kGuestBufferEvictEvery = 60;
    void EvictGuestBuffers();
    struct Geometry
    {
        Rhi::PipelineDesc desc; // elements and topology
        bool gpu = false, indexed = false;
        uint32_t count = 0;     // vertices or indices to draw
        uint32_t base_vertex = 0; // gpu: VGT_INDX_OFFSET, added to every index by the draw
        // Shaders that work from the vertex index (Translation::reads_index): the offset goes to
        // them instead, with the segments of a tessellated patch's edge and one texture per fetch.
        uint32_t index_offset = 0, patch_segments = 0;
        uint32_t pull[32] = {};
        // gpu: cached buffers
        struct Stream
        {
            Rhi::Buffer* buffer;
            uint32_t stride;
        };
        std::vector<Stream> gpu_streams;
        Rhi::Buffer* gpu_index = nullptr;
        bool gpu_index32 = false;
        // cpu: per-draw data
        std::vector<std::vector<uint8_t>> cpu_streams;
        std::vector<uint32_t> cpu_strides;
        std::vector<uint32_t> cpu_indices;
        // As a new one, but with the lists' memory kept.
        void Clear()
        {
            auto elements = std::move(desc.elements);
            elements.clear();
            desc = {};
            desc.elements = std::move(elements);
            gpu = indexed = gpu_index32 = false;
            count = base_vertex = index_offset = patch_segments = 0;
            std::fill(std::begin(pull), std::end(pull), 0u);
            gpu_index = nullptr;
            gpu_streams.clear();
            cpu_streams.clear();
            cpu_strides.clear();
            cpu_indices.clear();
        }
    };
    Geometry m_geometry; // RenderDraw's
    // The shaders' float constants as RenderDraw last read them (Video::ShaderConstantsVersion).
    alignas(64) uint32_t m_constants[2][1024]{};
    uint32_t m_constants_version[2]{};
    uint32_t IndexOffset(uint32_t min_index, uint32_t max_index);
    bool CpuGeometry(uint32_t opcode, const uint32_t* data, uint32_t count, uint32_t initiator, const CompiledShader& vs, Geometry& g);
    bool GpuGeometry(uint32_t opcode, const uint32_t* data, uint32_t count, uint32_t initiator, const CompiledShader& vs, Geometry& g);
    struct ChunkSource
    {
        const uint8_t* data; // guest bytes the chunk is built from
        uint32_t bytes;
        uint32_t dst_offset; // where the built chunk goes in the GPU buffer
    };
    // Defined (and only used) in command_processor_draw.cpp: Source is ChunkSource(uint32_t),
    // Build is void(uint32_t, std::vector<uint8_t>&).
    template <typename Source, typename Build>
    bool RefreshGuestChunks(GuestBuffer& e, uint32_t buffer_size, uint32_t chunks, uint32_t first, uint32_t last, const char* name,
                            const Source& source, const Build& build);
    std::vector<uint8_t> m_chunk_run, m_chunk_bytes; // RefreshGuestChunks' scratch (capacity kept)
    // The vertex elements of a shader that computes its fetch indices, as textures (Geometry::pull).
    bool PullVertices(const CompiledShader& vs, Geometry& g);
    // The title's main menu is a picture on a surface in its 3D scene: hands the menu mouse the way from the
    // screen to that picture (menu_mouse.h).
    void NoteMenuSurface(const std::vector<MicrocodeVertexFetch>& fetches, const uint32_t (&vs_constants)[1024], const float ndc_scale[4], const float ndc_offset[4]);
    static bool ConvertVertexElement(const MicrocodeVertexFetch& f, const uint8_t* src, uint32_t endian, float out[4]);
    static uint32_t VertexElementBytes(uint32_t format);

    // Guest textures are checked against their guest bytes once per frame. A texture never
    // seen to change gets a sampled hash (SampledHash: 64 spread runs of 64 bytes) each frame
    // and its full hash every kFullCheckFrames frames (staggered by address); once it changes
    // it is dynamic and fully hashed every frame. A change the samples miss shows at most
    // kFullCheckFrames late. Those frames are counted by m_check_clock, 60 a second at most, so that
    // an unlocked frame rate does not check more often.
    static constexpr uint64_t kFullCheckFrames = 30;
    static constexpr uint8_t kSteadyFrames = 120; // Chunk::steady: then checked as a large draw's chunk
    static constexpr uint32_t kWritebackMaxSize = 512;   // resolves up to 512x512 are written to guest memory
    static constexpr size_t kWritebackMaxPending = 8;     // reads in flight
    static constexpr uint32_t kWritebackAlways = 64;      // resolves up to 64x64 are read whatever is in flight
    static uint64_t SampledHash(const uint8_t* data, size_t bytes, size_t runs = 64);
    struct GuestTexture
    {
        std::unique_ptr<Rhi::Texture> texture;
        uint64_t checked_frame = ~0ull; // frame the guest bytes were last checked
        uint64_t full_frame = 0;        // frame of the last full hash
        uint64_t hash = 0;              // XXH3 of the guest bytes last uploaded
        uint64_t sampled = 0;           // SampledHash of them
        bool uploaded = false, dynamic = false;
        // Material overrides: the replacement in the texture (null: the guest's texels) and the
        // surface's material (its top level's identity's).
        const MaterialOverrides::Image* replacement = nullptr;
        MaterialOverrides::Material material;
        uint64_t identity = 0; // its top level's
        bool waiting = false;  // for its replacement's read (DirectStorage)
        bool glyph = false;    // one of the title's controller prompts (button_glyphs.h)
        bool opaque = false;   // its top level's alpha is 1 everywhere (OpaqueTexels; ray tracing on)
    };
    struct ResolvedTexture
    {
        std::unique_ptr<Rhi::Texture> texture;
        uint32_t width = 0, height = 0; // in the title's pixels (texture may be larger: SurfaceScale)
        bool swap_rb = false; // RB_COPY_DEST_INFO swap: red and blue exchanged in memory
        // Resolves of a scene drawn at a lower render resolution land here first, at the
        // render size, before they are upscaled or stretched into texture.
        std::unique_ptr<Rhi::Texture> low;
        // Depth resolves: the depth as R32_FLOAT (0-1), for titles that sample the copy as
        // k_24_8 (format 22) rather than rebuilding it from an 8_8_8_8 view (Condemned 2).
        std::unique_ptr<Rhi::Texture> depth;
        // A texture fetch narrower (or shorter) than the resolve's pitch, e.g. a 424-texel-wide
        // fetch of a 448-pitch resolve (widescreen quarter-size targets): sampling `texture`
        // would spread the fetch's 0-1 over the padding too. `fetch` holds the fetch's own
        // rect, copied again whenever a resolve wrote `texture` since (`resolves`).
        std::unique_ptr<Rhi::Texture> fetch;
        // A stacked texture's slices (BindStack): as resolved, `width` columns each, and the fetch's
        // own size side by side.
        std::unique_ptr<Rhi::Texture> stack, stack_fetch;
        uint64_t stack_resolves = ~0ull;
        uint64_t resolves = 0, fetch_resolves = ~0ull;
        uint64_t last_frame = ~0ull; // m_frames of its latest resolve (resolve writeback)
    };

    struct FrameStats
    {
        uint32_t draws = 0;
        uint32_t indices = 0;
        uint32_t rendered = 0, resolves = 0, buffer_uploads = 0, texture_uploads = 0;
        std::map<uint32_t, uint32_t> prim_types;   // primitive type -> draws
        std::map<uint32_t, uint32_t> other_ops;    // opcode -> packets not yet interpreted
        std::map<std::pair<uint64_t, uint64_t>, uint32_t> shader_pairs; // (VS hash, PS hash) -> draws
        bool operator==(const FrameStats&) const = default;
    };

    Rhi::Device* m_device = nullptr;
    uint32_t m_trace_frames = 0, m_trace_first = 0;
    uint32_t m_show_resolve = 0;
    uint32_t m_show_draw = 0;
    std::unique_ptr<Rhi::Texture> m_draw_snapshot; // --show-draw copy of the logical target
    std::string m_shader_dump_dir;
    uint32_t m_draw_in_frame = 0;
    std::map<std::tuple<bool, uint64_t, uint32_t, uint32_t>, CompiledShader> m_compiled;
    uint32_t m_compiled_ok = 0, m_compiled_failed = 0;
    // Time the GPU thread spent making shaders and pipelines (the stutter that pre-compilation
    // removes), this frame and in total: translation to HLSL, DXIL (compiled or read from the
    // disk cache), pipeline state objects (created or loaded from the pipeline library).
    struct ShaderWork
    {
        double translate_ms = 0, compile_ms = 0, pipeline_ms = 0, wait_ms = 0, compute_ms = 0;
        uint32_t shaders = 0, pipelines = 0, prefetched = 0, compute = 0; // compute: ray tracing, NRD, Photo Mode
        double texture_ms = 0, texture_mb = 0; // textures loaded: untiling, swapping and upload
        double buffer_ms = 0;                  // guest buffers made (CreateBuffer)
        uint32_t buffers = 0;
    } m_work_frame, m_work_total;
    // Vertex shaders being made ahead (PrefetchShader), by microcode hash. GPU thread only; the
    // pool's workers only fill the futures. Declared after everything the jobs use.
    struct Prefetched
    {
        CompiledShader shader;
        std::string error;
        bool translated = false;
    };
    std::unordered_map<uint64_t, std::future<Prefetched>> m_prefetched;
    WorkerPool m_prefetch_pool{4}; // 8 measured no better: the wait is lead time, not compile throughput
    uint32_t m_work_logged = 0, m_long_logged = 0;
    std::chrono::steady_clock::time_point m_last_swap_time{};
    struct BytesHash
    {
        using is_transparent = void;
        size_t operator()(std::string_view s) const; // XXH3
    };
    uint64_t ShaderHash(const uint32_t* microcode, uint32_t dwords);
    std::unordered_map<std::string, uint64_t, BytesHash, std::equal_to<>> m_shader_hashes; // microcode -> HashDwords
    std::map<uint64_t, uint32_t> m_containers_by_microcode; // microcode hash -> container address
    std::map<uint64_t, Shader> m_shaders;                   // microcode hash -> shader
    uint64_t m_vs = 0, m_ps = 0;                            // currently loaded shaders
    bool m_vs_no_exec = false;                              // m_vs has no EXEC: its draws are skipped
    uint64_t m_no_exec_draws = 0;
    FrameStats m_frame, m_last_logged;
    uint64_t m_frames = 0;
    uint64_t m_check_clock = 0; // kFullCheckFrames
    std::chrono::steady_clock::time_point m_check_time{};
    uint32_t m_summaries = 0;

    std::unique_ptr<Rhi::Texture> m_rt;                                   // logical eDRAM colour target
    std::unique_ptr<Rhi::Texture> m_depth;                                // logical eDRAM depth-stencil target
    // Colour target 1, made by the first draw that writes it: the logical target's size (never
    // m_own_surface's). SecondTarget: whether the draw being set up writes it.
    std::unique_ptr<Rhi::Texture> m_rt1;
    bool SecondTarget(const CompiledShader& ps, const Rhi::PipelineDesc& desc);
    bool EnsureTargets();
    // eDRAM surfaces (EnsureTargets): by the pitch of a surface with a texture of its own size (0:
    // the logical target's), the base tile, and whether the format needs more than 8 bits.
    struct TargetKey
    {
        uint32_t own = 0, base = 0;
        bool hdr = false;
        auto operator<=>(const TargetKey&) const = default;
    };
    TargetKey m_rt_key, m_depth_key; // m_rt's and m_depth's
    std::set<TargetKey> m_colour_drawn; // surfaces the title has drawn colour into
    std::map<TargetKey, std::unique_ptr<Rhi::Texture>> m_parked_rt, m_parked_depth;
    void UnpackColour(uint32_t v, uint32_t format, float (&rgba)[4]);
    static constexpr uint32_t kTextureSpan = 16 << 20; // more than a texture's bytes (4096x4096 DXT5)
    uint64_t m_export_copies = 0;
    bool MemoryExportCopy(uint32_t opcode, uint32_t initiator);
    static constexpr uint32_t kMaxStack = 64; // a fetch constant's most slices
    uint32_t BindStack(uint32_t n);
    bool TextureGamma(uint32_t n);
    bool ClearColourThroughDepth(uint32_t prim, const Geometry& g);
    // The title draws a 1280x720 screen; its surfaces are kept at the display's size and shape
    // (Port::ResolveRenderSize). These are the current target's size in the title's pixels and the
    // host pixels per title pixel of the surface being drawn or resolved: 1 for the small and
    // square ones (bloom, cube maps, shadow map), whose look depends on their size.
    void SurfaceScale(uint32_t pitch, float& kx, float& ky) const;
    static Rhi::Rect ToHost(const Rhi::Rect& r, float kx, float ky);
    uint32_t TargetWidth() const;
    uint32_t TargetHeight() const;
    bool m_own_surface = false;
    // eDRAM surface views (command_processor_draw.cpp, SurfaceViewScale): the MSAA mode of the
    // logical target's pixels, by surface row width in samples (pitch x horizontal samples),
    // taken from the last depth-tested triangle draw of that width.
    std::map<uint32_t, uint32_t> m_logical_msaa_by_row;
    // Predicated tiling: the logical x of each tile (minus its window offset), this frame's
    // and the last frame's, for clears drawn between tiles in eDRAM coordinates (TileClearShifts).
    std::vector<int32_t> m_tile_x, m_tile_x_last;
    std::vector<int32_t> TileClearShifts(uint32_t prim, const Rhi::PipelineDesc& desc, uint32_t window_br);
    bool SurfaceViewScale(uint32_t prim, const Rhi::PipelineDesc& desc, float& kx, float& ky);
    // Hash of a tuple of 32-bit keys (the guest caches are looked up for every draw).
    struct KeyHash
    {
        template <typename... T>
        size_t operator()(const std::tuple<T...>& key) const
        {
            uint64_t h = 0xCBF29CE484222325ull;
            std::apply([&](auto... v) { ((h = (h ^ uint64_t(v)) * 0x100000001B3ull, h ^= h >> 29), ...); }, key);
            return size_t(h);
        }
    };
    std::unordered_map<std::tuple<uint32_t, uint32_t, uint32_t, uint32_t, uint32_t>, GuestTexture, KeyHash> m_guest_textures; // by base + fetch constant
    float m_mip_bias = 0.0f; // of the draw being set up (BindTexture)
    MaterialOverrides m_materials;
    ButtonGlyphs m_glyphs;
    Port::PromptSet m_prompt_set = Port::PromptSet::Xbox; // the set uploaded
    bool m_materials_on = false; // overrides applied (graphics.ini MaterialOverrides and a materials folder)
    // Bindless texture index -> its material, for textures whose material an .ini set (CaptureDraw).
    std::unordered_map<uint32_t, MaterialOverrides::Material> m_texture_materials;
    // Bindless indices of textures whose alpha is 1 everywhere (GuestTexture::opaque).
    std::unordered_set<uint32_t> m_opaque_textures;
    std::unordered_map<std::tuple<uint32_t, uint32_t, uint32_t, uint32_t, uint32_t>, GuestBuffer, KeyHash> m_guest_buffers; // kind, phys, size/count, flags, layout
    std::map<uint32_t, ResolvedTexture> m_resolved;                       // by physical base
    // Small colour resolves read back and written to guest memory (WriteBackResolves): the CPU
    // reads some, e.g. the CharacterTool's JPEG thumbnail of the character.
    struct ResolveWriteback
    {
        uint64_t ticket = 0;
        uint32_t base = 0, pitch = 0, height = 0, endian = 0;
        bool swap_rb = false;
    };
    std::vector<ResolveWriteback> m_writebacks;
    void RequestResolveWriteback(ResolvedTexture& rt, uint32_t base, uint32_t pitch, uint32_t height, uint32_t endian, bool one_off);
    void WriteResolve(const ResolveWriteback& w, const std::vector<uint8_t>& rgba);
    void WriteBackResolves();
    // The pipeline key's bytes hashed with XXH3 (std::hash<std::string> walks them a byte at a
    // time, slower than the std::map this replaced in Big Bumpin's arena).
    struct KeyBytesHash
    {
        size_t operator()(const std::string& key) const; // command_processor_draw.cpp
    };
    std::unordered_map<std::string, std::unique_ptr<Rhi::Pipeline>, KeyBytesHash> m_pipelines; // by pipeline description
    std::string m_pipeline_key; // RenderDraw's key, kept so that its storage is reused draw to draw
    std::unique_ptr<Rhi::Pipeline> m_depth_pack;                          // depth resolve packing pass
    std::unique_ptr<Rhi::Texture> m_stencil_copy;                         // its stencil (R8_UNORM, CopyStencil)
    bool m_depth_pack_failed = false;
    std::map<std::pair<Rhi::Format, bool>, std::unique_ptr<Rhi::Pipeline>> m_stretch; // Stretch's pass, by target format and alpha only
    bool m_stretch_failed = false;
    std::set<std::string> m_logged_once;
    std::bitset<0x4000> m_pitch_logged; // RB_SURFACE_INFO pitches already reported
    Rhi::Texture* m_front = nullptr;
    Rhi::Texture* m_present = nullptr; // debug view shown instead of m_front (this frame)
    // Camera jitter. While on, the 3D scene's draws of each frame are shifted by m_jitter
    // pixels (a Halton(2, 3) sequence of m_jitter_phases offsets in [-0.5, 0.5)), folded into the
    // viewport offset (g_NdcOffset). The scene is drawn in tiles (predicated tiling: 640-pixel
    // eDRAM surfaces at 1728x720, each ending in a colour resolve to the full-size scene
    // texture), then post-processing and the HUD. Jittered: draws with a full-height scissor
    // (not the shadow map or the 320x240 reflection) that are not rectangle lists (screen-space
    // passes), while the frame has a scene camera and the scene colour has not been resolved
    // across the whole width yet, i.e. before post-processing and the HUD.
    bool JitterDraw(uint32_t prim) const;
    bool SceneDraw() const; // JitterDraw without the primitive test
    bool SceneCameraDraw() const; // SceneDraw whether or not jitter or an upscaler is on
    bool SceneTileScissor() const; // the window scissor is a predicated tile's (full height or width)
    uint32_t SurfaceRow() const;
    void NoteSceneSurface(uint32_t prim, const Rhi::PipelineDesc& desc);
    std::set<uint32_t> m_scene_rows; // row widths of the scene's surfaces (NoteSceneSurface)
    void NoteSceneColourResolve(uint32_t base, int32_t left, int32_t top, int32_t right, int32_t bottom);
    bool m_jitter_on = false;          // --jitter (also on while an upscaler is)
    uint32_t m_jitter_index = 0;
    float m_jitter[2] = {};
    bool m_jittered = false;           // a draw was jittered this frame
    bool m_logged_jitter = false;
    uint32_t m_scene_colour_base = 0;  // the frame's first full-size colour resolve destination
    uint32_t m_last_draw_surface = 0;  // RB_SURFACE_INFO of the last draw that was not a resolve
    bool m_frame_depth_taken = false;  // the scene's depth was resolved this frame
    bool m_scene_resolved = false;     // the scene colour is resolved over the whole screen
    float m_scene_depth_scale = 1.0f, m_scene_depth_offset = 0.0f; // the scene draws' viewport z
    uint32_t m_scene_draws_frame = 0;   // depth-tested draws with the scene camera this frame
    bool m_picture_drawn = false;
    // Lights read from draw constants this frame (CollectRegisterLights), by value.
    void CollectRegisterLights(const uint32_t* vs_constants, const CompiledShader& vs);
    std::vector<Video::SceneLight> m_register_lights; // this frame's, merged (AddSceneLight at its end)
    std::vector<uint32_t> m_register_light_draws;     // how many draws had each
    std::vector<uint8_t> m_register_light_object;     // each came through an object's transform
    uint64_t m_register_lights_frame = 0;
    bool m_register_clip_ok = false;
    // The sun's share of lit draws' light (Video::LightRegisterLayout::ambient_register): this
    // frame's sum and count, and the last frame's mean (0: not measured).
    double m_sun_share_sum = 0.0;
    double m_sun_share_rgb_sum[3] = {};
    float m_sun_share_rgb[3] = {}; // the same for red, green and blue: a warm sun leaves a blue shadow
    uint32_t m_sun_share_count = 0;
    float m_sun_share = 0.0f;
    uint64_t m_sun_share_logged = 0;
    double m_register_clip_to_world[16] = {}; // the frame's scene camera, inverted
    void FlushRegisterLights(uint64_t frame);        // a movie or menu backdrop picture was drawn this frame (Port::SetPillarboxedPicture)
    bool m_tile_scene_drawn = false;     // the tile being drawn has drawn with the scene camera
    bool m_tile_depth_taken = false;     // its depth is copied (its depth resolve came before its colour)
    // Vertical predicated tiling (the DOWNPOUR titles): a band's last resolve clears its eDRAM (copy
    // control colour clear), and the next band, drawn with the window offset moved up by the
    // band's height, starts in that cleared eDRAM. The logical target keeps each band at its own
    // rows, so the clear is carried to the next band's rows when its first draw comes
    // (CarryBandClear). Without it the rows below the first band kept what was drawn there
    // before: at 21:9 Big Bumpin's menus showed the movie's 1280x720 picture outside the
    // centred 16:9 menu.
    struct BandClear
    {
        bool pending = false;
        uint32_t window = 0;   // PA_SC_WINDOW_OFFSET of the band that was resolved
        Rhi::Rect rect;        // its rows, in the logical target's pixels as drawn
        float scale_y = 1.0f;  // those pixels per logical row
        float rgba[4] = {};
    } m_band_clear;
    void NoteBandClear(uint32_t copy_control, const Rhi::Rect& read_rect, float scale_y, int32_t full_width);
    void CarryBandClear();
    mutable int m_scene_camera = -1; // this frame: -1 not known yet, 0 none, 1 has one
    mutable float m_scene_near = 0;  // its near plane (view_to_clip row 2 = (0, 0, 1, -near)), 0 if none
    uint64_t m_last_swap = 0;        // index of the last swap (the frame drawn now is the next)
    bool m_frame_started = false;    // a packet of the next frame was executed (RenderSubmitStart marked)
    SceneBuffers m_scene;
    // Element mask buffers (element_masks.h, graphics.ini MaskBuffers): the HUD-less colour and
    // the HUD / arms masks, built at each swap.
    ElementMasks m_masks;

    // Temporal upscaler (graphics.ini Upscaler, PC Settings > Upscaler). Once the scene colour
    // is resolved across the width, the scene buffers are exported and the upscaler
    // reconstructs the scene texture from it, the depth and the motion vectors; the result
    // replaces the scene texture before post-processing and the HUD sample it. At the logical
    // size (native anti-aliasing), or from a lower render resolution (UpscalerMode, below).
    void UpdateUpscaler(); // at each swap: follow the setting (create / drop the upscaler)
    // input: the scene colour at the render resolution (scene itself at native resolution).
    // True if scene now holds the upscaled picture.
    bool UpscaleScene(Rhi::Texture& scene, Rhi::Texture& input);
    // Photo Mode's depth of field (runtime/kernel/photo_mode.h), right after the scene colour is
    // resolved (and upscaled), before post-processing and the HUD: a gather blur of the scene
    // texture by each pixel's distance from the focus (the depth at the screen centre).
    void PhotoDepthOfField(Rhi::Texture& scene);
    std::unique_ptr<Rhi::ComputePipeline> m_dof_pipeline;
    bool m_dof_failed = false;
    std::unique_ptr<Rhi::Texture> m_dof_source, m_dof_output;
    // Upscaler modes below Native (graphics.ini UpscalerMode): the 3D scene is drawn at
    // m_render_size, the top-left of the logical targets, and its resolves are upscaled to the
    // logical size; post-processing and the HUD that follow are drawn at the logical size as
    // before. Scaled: the draws JitterDraw picks (rectangle lists included), and any other draw
    // on the same eDRAM surface (RB_SURFACE_INFO) until the scene colour is resolved; the
    // full-size resolves of that phase read and clear the scaled rectangle.
    bool ScaledDraw();
    Rhi::Rect ScaleRect(const Rhi::Rect& logical) const;
    bool m_scaled = false;             // the upscaler renders below the logical size
    uint32_t m_render_size[2] = {};    // then its render size
    bool m_scaled_drawn = false;       // this frame: a draw was scaled
    uint32_t m_scaled_surface = 0;     // its RB_SURFACE_INFO
    uint32_t m_partial_scene_draws = 0; // scaled draws without a full-height scissor (the first are logged)
    uint32_t m_jitter_phases = 8;      // Halton phases: 8 x (display / render size)^2
    std::unique_ptr<Rhi::Upscaler> m_upscaler;
    // The upscaler UpdateUpscaler replaced, kept for a few frames: the frame being recorded may
    // still dispatch it (its SDK resources must outlive that frame's commands on the GPU; FSR
    // freed at the swap removed the device).
    std::unique_ptr<Rhi::Upscaler> m_retired_upscaler;
    uint32_t m_retired_frames = 0;
    int m_upscaler_setting = -1;       // Port::Config::Upscaler and UpscalerMode the upscaler was made for
    uint32_t m_upscaler_size[2] = {};  // and its size
    std::unique_ptr<Rhi::Texture> m_upscaled;
    std::unique_ptr<Rhi::Texture> m_upscale_alpha; // native upscaling: the scene before it, for its alpha
    bool m_upscaler_reset = true;      // no history for the next upscale
    uint64_t m_upscaled_frames = 0;
    std::chrono::steady_clock::time_point m_last_upscale{};
    // Frame generation's inputs (SetFrameGenerationInputs), at each swap.
    void SetFrameGenerationInputs(uint64_t swap_index, bool debug_view);
    std::chrono::steady_clock::time_point m_last_fg_frame{};
    uint64_t m_fg_frames = 0;
    bool m_fg_reset = true;
    // Dynamic resolution (graphics.ini DynamicResolution = target fps): at each swap, the
    // render size moves between the upscaler's size for the mode (m_mode_render_size) and the
    // smallest it takes (m_min_render_size), in steps of kDrsStep of the mode's size per axis,
    // so that the GPU frame time (Rhi::Device::GpuFrameMs) fits 90% of the target frame time.
    void UpdateDynamicResolution();
    void SetRenderScale(float scale);
    static constexpr float kDrsStep = 0.05f;
    static constexpr uint32_t kDrsInterval = 15; // frames between changes (the GPU time lags a few)
    uint32_t m_mode_render_size[2] = {};
    uint32_t m_min_render_size[2] = {};
    float m_drs_scale = 1.0f;     // of m_mode_render_size, per axis
    float m_drs_gpu_ms = 0.0f;    // smoothed GPU frame time of scene frames
    uint32_t m_drs_frames = 0;    // scene frames since the last change
    uint32_t m_drs_changes = 0;   // changes made (the first are logged)
    float m_drs_target = -1.0f;   // the target the range was last logged for

    // Per-object motion: the matrix that placed each scene draw (c0-c3) is kept under a draw key
    // (VS, PS, vertex and index buffers, count, base vertex), and the same key in the next frame
    // finds it. A mesh drawn several times (trees, rails, wheels) has several under its key; the one
    // taken is the one nearest to where the draw would have been, had only the camera moved.
    // NoteObjectDraw gives the matrix from the draw's clip space to its previous one (row-major,
    // column vectors), or false without a match.
    bool NoteObjectDraw(const Geometry& g, const uint32_t* vs_constants, float (&to_previous)[16]);
    void EndObjectFrame();
    bool m_object_motion = false;
    // The motion variants of the scene shaders (object_motion_shader.h), by the
    // original's compiled shader, and the logical-size motion target the scene draws write
    // beside the colour target (RGBA16F: motion in pixels, z = 1 where written).
    const CompiledShader* GetMotionShader(bool pixel, const CompiledShader& original, uint64_t hash);
    std::unordered_map<const CompiledShader*, CompiledShader> m_motion_shaders;
    std::unique_ptr<Rhi::Texture> m_object_motion_rt;
    bool m_object_motion_failed = false;
    // [m_draw_current]: this frame. The map gives each key's last draw, m_draw_next the one of the
    // same key before it (kNoDraw: none).
    struct DrawMatrix
    {
        float m[4][4]; // clip = m * position
    };
    static constexpr uint32_t kNoDraw = ~0u;
    static constexpr float kMaxObjectStep = 5.0f; // world units (metres) an object moves in a frame, at most
    std::unordered_map<uint64_t, uint32_t> m_draw_keys[2];
    std::vector<uint32_t> m_draw_next[2];
    std::vector<DrawMatrix> m_draw_matrices[2];
    uint32_t m_draw_current = 0;
    // This frame's clip space to the previous frame's, for what stands still (row-major).
    mutable float m_clip_to_previous[16] = {};
    mutable bool m_clip_to_previous_valid = false;
    uint32_t m_object_draws = 0, m_object_matched = 0;          // this frame
    uint64_t m_object_frames = 0;

    // Scene geometry capture for ray tracing (scene_capture.h). The capture variants of the
    // vertex shaders by the original's compiled shader, their pipelines (by shader, layout and
    // topology), the draws captured this frame (keys), and the frame being collected.
    void CaptureDraw(const Geometry& g, const CompiledShader& vs, uint32_t prim, const uint32_t* vs_constants,
                     const uint32_t* ps_constants, const uint32_t* shared, bool alpha_test, const CompiledShader& ps);
    // The emitted light of the draw being captured (Video::EmissiveSources), false if none.
    bool DrawEmissive(const uint32_t* vs_constants, const uint32_t* ps_constants, float (&out)[3]);
    int32_t PixelConstantRegister(Shader& s, const char* name);
    // Pixel shader microcode hash -> the named constant's register, from the disc's packages
    // (built once, in the background, when a title names one).
    std::future<std::unordered_map<uint64_t, int32_t>> m_package_constants_future;
    std::unordered_map<uint64_t, int32_t> m_package_constants;
    int m_package_constants_state = 0; // 0 not started, 1 building, 2 ready
    uint32_t m_emissive_draws = 0;
    uint32_t m_opaque_alpha_tested = 0; // this frame's alpha-tested draws taken as opaque
    void EndCaptureFrame(uint64_t swap_index);
    static constexpr uint32_t kCaptureBytes = 32u << 20; // each: 1M vertices (Rhi::kCapturedVertexBytes)
    SceneObserver* m_observer = nullptr;
    std::unique_ptr<Rhi::Buffer> m_capture_buffers[2]; // a frame each in turn
    uint32_t m_capture_index = 0;                      // this frame's
    bool m_capture_failed = false;
    std::map<std::pair<const CompiledShader*, uint32_t>, CompiledShader> m_capture_shaders; // by the captured texture coordinates too
    std::unordered_map<std::string, std::unique_ptr<Rhi::Pipeline>> m_capture_pipelines;
    std::unordered_map<uint64_t, uint32_t> m_capture_keys; // this frame
    CapturedScene m_captured;
    bool m_capture_started = false; // this frame: the camera is known and the buffer bound once
    bool m_capture_camera = false;  // and it is usable
    // Traced shadows in the title's own shadow map shaders (XenosShader, TraceShadowMap). An object is an
    // index buffer and a count, the same in its shadow map and in the picture.
    void NoteShadowMapDraw(const Geometry& g);
    bool ShadowCastersCaptured() const; // nearly all of the shadow map's triangles are in the traced scene
    static uint64_t CasterKey(const Geometry& g);
    std::vector<std::pair<uint64_t, uint32_t>> m_shadow_map_draws; // into the shadow map being made: object, indices
    bool m_shadow_map_used = false;                                // it has been drawn with: the next draw into it starts another
    struct Caster
    {
        uint64_t frame;
        uint32_t group;
    };
    std::unordered_map<uint64_t, Caster> m_casters;                // object: the last frame it was drawn into one, and that map's number
    uint32_t ShadowGroup() const { return uint32_t(m_shadow_map_draws.front().first % 4095) + 1; } // by its first object
    std::unordered_map<uint64_t, uint64_t> m_captured_objects;     // object: the last frame it was captured
    uint64_t m_traced_shadows = 0, m_map_shadows = 0;              // shadows drawn each way
    uint32_t m_capture_skipped = 0; // this frame: draws left out (buffer full)
    uint64_t m_capture_frames = 0;

    // Ray-traced shadows (scene_capture.h, TraceQuery). A light's shadow group: the stencil
    // quad that sets its rectangle to the reference value, the shadow volumes, then its draws.
    // RtShadowDraw is called for every draw: true when the draw is a shadow volume that the
    // traced stencil has replaced (not drawn).
    bool RtShadowDraw(const Rhi::PipelineDesc& desc, uint32_t depth_control, uint8_t stencil_ref,
                      const uint32_t* vs_constants, const Rhi::Rect& scissor, float width, float height);
    bool TraceShadowStencil(const Video::SceneLight& light, const Rhi::Rect& scissor, uint8_t value, float width,
                            float height);
    // Soft shadows: traces the group's light (mask: the fraction blocked) and keeps the colour
    // target as it is before the light's draws (m_light_before); ShadowLightDraw notes them;
    // once they are over FlushShadowLight copies the result (m_light_after) and writes
    // lerp(before, after, 1 - mask) back, whatever the draws' blending.
    bool TraceShadowSoft(const Video::SceneLight& light, const Rhi::Rect& scissor, uint8_t ref, float width, float height,
                         bool pass = false);
    // Condemned 2's lights (docs/phase5-rt.md, hybrid RT): no shadow volumes; each light adds
    // its light in a run of additive draws (ONE + ONE, depth tested, not written), the world
    // geometry's with the light's world position in vertex constant 212. The first such draw
    // of a light starts a soft-shadow group (pass = true) over its tile: the light's draws are
    // weighed by its traced visibility, and the baked lighting of the base pass is left alone.
    void RtLightPassDraw(const Rhi::PipelineDesc& desc, const uint32_t* vs_constants, const Rhi::Rect& scissor, float width,
                         float height);
    static bool LightPassDraw(const Rhi::PipelineDesc& desc);
    uint64_t m_pass_groups = 0, m_pass_unknown = 0;
    float m_pass_light[3] = {};
    bool ShadowLightDraw(const Rhi::PipelineDesc& desc, uint8_t stencil_ref, const Rhi::Rect& scissor);
    void FlushShadowLight();
    // Fills query (camera, clip to world, a depth copy of rect); false if it cannot.
    bool MakeTraceQuery(const Rhi::Rect& rect, float width, float height, TraceQuery& query);
    // Ray-traced ambient occlusion. Each tile of the scene starts with the game's base pass
    // (depth written, no blending: the ambient term) before its lights add their light. At the
    // first blended draw after base-pass draws, the tile's colour is multiplied by the traced
    // occlusion.
    void RtAoDraw(bool base_pass, bool blended, const Rhi::Rect& scissor, float width, float height);
    bool m_rt_ao = false, m_rt_gi = false;
    // Ray-traced reflections: draws whose pixel shader samples a cube map trace their
    // reflection rays (SPEC_CONSTANT_RT_REFLECTIONS) with the observer's bindings, asked for
    // once a frame.
    bool RtReflectionsBound(float width, float height);
    bool m_rt_reflections = false;
    uint64_t m_reflection_frame = 0; // the frame (m_last_swap + 1) m_reflection_bindings are for
    bool m_reflection_ok = false;
    Rhi::RasterRayBindings m_reflection_bindings;
    bool m_ao_pending = false; // base-pass draws since the last occlusion pass
    Rhi::Rect m_ao_rect;
    uint64_t m_ao_done_frame = 0;      // the frame m_ao_done is for
    std::vector<Rhi::Rect> m_ao_done;  // tile rectangles already given their occlusion this frame
    std::unique_ptr<Rhi::Pipeline> m_ao_apply;
    bool m_ao_apply_failed = false;
    // Ray-traced sun shadows for titles lit per draw from constants (RtSunDraw): as the
    // occlusion, once a tile's base pass is drawn.
    void RtSunDraw(bool base_pass, bool blended, const Rhi::Rect& scissor, float width, float height);
    // When a band's solid draws are over (this title mixes see-through draws into them: soft tree
    // edges, decals): once as many are drawn as in the band before, whose list is the same, or
    // at the band's first resolve. The frame's first band goes by the last frame's.
    void RtBandDraw(bool solid, bool blended, const Rhi::Rect& scissor, float width, float height);
    void RtBandEnd();
    uint32_t m_band_solid = 0, m_band_solid_before = 0;
    // Every band draws the whole scene, so the frame's geometry is complete, and built, when the
    // first band's solid draws are over: the frame's own light is traced through it.
    void BuildCapture(uint64_t frame);
    uint64_t m_capture_built = 0;            // the frame built so
    Rhi::Texture* m_capture_view = nullptr; // its --rt-view, shown at the swap
    float m_band_width = 0.0f, m_band_height = 0.0f;
    bool m_sun_pending = false;
    Rhi::Rect m_sun_rect;
    uint64_t m_sun_done_frame = 0;
    std::vector<Rhi::Rect> m_sun_done;
    std::unique_ptr<Rhi::Pipeline> m_sun_apply;
    // Draws of the title's materials with their own shadow rule (Video::ShadowMaterials) mark their
    // pixels with this stencil value while the sun's shadows are traced, every other solid draw
    // with 0; the shadows are applied to the two apart.
    static constexpr uint8_t kShadowMaterialStencil = 0x80;
    std::unique_ptr<Rhi::Pipeline> m_sun_apply_material;
    float m_shadow_material_colour[3] = {0.4f, 0.4f, 0.4f};
    bool m_sun_apply_failed = false;
    uint64_t m_sun_passes = 0;
    bool m_rt_shadows = false;
    std::function<void()> m_settings_applier; // SetSettingsApplier
    uint32_t m_settings_generation = 0;
    struct ShadowGroup
    {
        bool active = false, decided = false, traced = false;
        uint8_t ref = 0;
    } m_shadow_group;
    uint64_t m_shadow_lights_frame = 0;
    std::vector<Video::SceneLight> m_shadow_lights;
    // The frame's clip -> eye-relative world and eye (object volumes' lights, RtShadowDraw).
    bool m_shadow_camera = false;
    Video::SceneCamera m_shadow_camera_data;
    float m_shadow_clip_to_world[16] = {};
    std::unique_ptr<Rhi::Pipeline> m_shadow_stencil;
    bool m_shadow_stencil_failed = false;
    bool m_rt_soft_shadows = false;
    struct ShadowLight
    {
        bool active = false;
        uint8_t ref = 0;
        bool pass = false; // a light pass's group (RtLightPassDraw), not a stencil group
        Rhi::Rect rect;  // traced (the mask's pixels)
        Rhi::Rect drawn; // the light's draws' scissors, together (they may reach past rect)
        Rhi::Texture* mask = nullptr;
        float width = 0, height = 0;
        uint32_t draws = 0;
    } m_shadow_light;
    std::unique_ptr<Rhi::Texture> m_light_before, m_light_after;
    std::unique_ptr<Rhi::Pipeline> m_shadow_composite;
    bool m_shadow_composite_failed = false;
    uint64_t m_soft_groups = 0;
    uint64_t m_shadow_traced = 0, m_shadow_kept = 0, m_shadow_object_groups = 0; // groups, for the log
};
