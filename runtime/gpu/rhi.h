#pragma once
// Thin render hardware interface. Every graphics-API call of runtime/gpu goes through it, so
// the D3D12 backend (primary) and the Phase 6 Vulkan backend are interchangeable. API-specific
// code lives only in the backend folders (runtime/gpu/d3d12/, later runtime/gpu/vulkan/;
// CLAUDE.md §2 "Respect the RHI boundary"); this header and its users stay API-neutral.
//
// Binding model (matches xenos_shader_common.h): three constant blocks (vertex constants,
// pixel constants, shared constants), and bindless textures and samplers addressed by the
// indices that the shared constants carry.
//
// Recording: all calls except Resize come from one thread (the GPU command-processor thread).
// Recording calls go into the current frame, which opens on the first call after EndFrame.
// EndFrame submits the frame and presents it.

#include "render_caps.h"
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

struct ImDrawData; // Dear ImGui (runtime/thirdparty/imgui), for the overlay

namespace Rhi
{
    struct NativeWindow
    {
        void* hwnd = nullptr; // Win32 HWND (both backends on Windows)

        // Other systems (Linux, Steam Deck; Phase 6 milestone 6): the windowing layer makes the
        // Vulkan surface, so the backend needs no window-system code of its own. `handle` is the
        // windowing layer's window; the functions are set by it (the presenter, with SDL).
        void* handle = nullptr;
        // The instance extensions a surface for this window needs.
        const char* const* (*vulkan_instance_extensions)(uint32_t* count) = nullptr;
        // Makes the surface: `instance` is a VkInstance, `surface` receives a VkSurfaceKHR.
        bool (*create_vulkan_surface)(void* handle, void* instance, uint64_t* surface) = nullptr;
    };

    enum class Format : uint8_t
    {
        Unknown,
        R8_UNORM,
        R8G8_UNORM,
        R8G8B8A8_UNORM,
        R8G8B8A8_SNORM,
        R8G8B8A8_UINT,
        R10G10B10A2_UNORM, // HDR10 back buffers
        R16G16_FLOAT,
        R16G16B16A16_FLOAT,
        R32_FLOAT,
        R32G32_FLOAT,
        R32G32B32_FLOAT,
        R32G32B32A32_FLOAT,
        BC1_UNORM, // block-compressed: 4x4 texel blocks, sizes in texels a multiple of 4
        BC2_UNORM,
        BC3_UNORM,
        BC5_UNORM, // two BC4 channels (Xenos DXN)
        D32_FLOAT_S8, // depth-stencil (32-bit float depth, 8-bit stencil)
        // Compute work's own textures (a denoiser's, runtime/rt/rt_denoiser.cpp):
        R8_UINT,
        R16_FLOAT,
        R16_UNORM,
        R16_UINT,
        R32_UINT,
        R16G16B16A16_UNORM,
        R16G16B16A16_SNORM,
        // Material overrides' textures (runtime/gpu/material_overrides.h)
        BC7_UNORM,
    };
    uint32_t FormatBytes(Format format); // bytes per texel / element, per 4x4 block for BCn (rhi.cpp)
    bool IsBlockCompressed(Format format);

    // Texture component mapping for sampling: per output component (x, y, z, w), the source
    // component 0-3, or 4 = constant 0, 5 = constant 1.
    struct Swizzle
    {
        uint8_t c[4] = {0, 1, 2, 3};
        bool operator==(const Swizzle&) const = default;
    };

    enum class TextureKind : uint8_t { Texture2D, Texture3D, Cube };

    // Asynchronous file reads into memory (Device::CreateFileStreamer). Read queues a read of
    // `bytes` at `offset` of the file into `dest`, which must stay valid until the read is no
    // longer Pending; it returns 0 if the file cannot be opened. Submit starts what was queued.
    // Single-threaded (the caller's thread).
    class FileStreamer
    {
    public:
        enum class State : uint8_t { Pending, Done, Failed };
        virtual ~FileStreamer() = default;
        virtual uint64_t Read(const std::filesystem::path& path, uint64_t offset, uint32_t bytes, void* dest) = 0;
        virtual void Submit() = 0;
        virtual State Poll(uint64_t ticket) = 0;
        virtual const char* Name() const = 0;
    };

    struct TextureDesc
    {
        uint32_t width = 1, height = 1;
        TextureKind kind = TextureKind::Texture2D;
        uint32_t depth = 1; // Texture3D: depth slices (Cube: always 6 faces)
        uint32_t mips = 1;  // levels, each half the size of the one before (not Texture3D or render targets)
        Format format = Format::R8G8B8A8_UNORM;
        bool render_target = false;
        bool depth_stencil = false; // format D32_FLOAT_S8
        bool unordered_access = false; // written by compute work (an upscaler's output)
        // Render targets: the colour they are usually cleared to (D3D12's optimized clear
        // value; clears to another colour are slower and the debug layer warns, ID 820).
        float clear_color[4] = {0, 0, 0, 0};
        const char* name = "";
    };

    class Texture
    {
    public:
        virtual ~Texture() = default;
        virtual uint32_t Width() const = 0;
        virtual uint32_t Height() const = 0;
        virtual Format GetFormat() const = 0;
    };

    // GPU buffer for vertex and index data that stays valid across frames.
    class Buffer
    {
    public:
        virtual ~Buffer() = default;
        virtual uint32_t Size() const = 0;
    };

    enum class Filter : uint8_t { Point, Linear };
    enum class AddressMode : uint8_t { Wrap, Mirror, Clamp, Border };
    struct SamplerDesc
    {
        Filter min = Filter::Linear, mag = Filter::Linear, mip = Filter::Point;
        AddressMode u = AddressMode::Clamp, v = AddressMode::Clamp, w = AddressMode::Clamp;
        uint8_t anisotropy = 1; // above 1: anisotropic filtering with as many taps at most (min and mag Linear)
        float mip_bias = 0.0f;
        bool operator==(const SamplerDesc&) const = default;
    };

    enum class Topology : uint8_t { PointList, LineList, LineStrip, TriangleList, TriangleStrip };
    enum class CullMode : uint8_t { None, Front, Back };
    enum class BlendFactor : uint8_t
    {
        Zero, One, SrcColor, InvSrcColor, SrcAlpha, InvSrcAlpha, DestColor, InvDestColor,
        DestAlpha, InvDestAlpha, Constant, InvConstant, SrcAlphaSaturate,
    };
    enum class BlendOp : uint8_t { Add, Subtract, RevSubtract, Min, Max };
    enum class CompareFunc : uint8_t { Never, Less, Equal, LessEqual, Greater, NotEqual, GreaterEqual, Always };
    // Xenos order (xenos.h StencilOp).
    enum class StencilOp : uint8_t { Keep, Zero, Replace, IncrementClamp, DecrementClamp, Invert, IncrementWrap, DecrementWrap };

    struct StencilFace
    {
        CompareFunc func = CompareFunc::Always;
        StencilOp fail = StencilOp::Keep, depth_fail = StencilOp::Keep, pass = StencilOp::Keep;
    };

    struct Rect
    {
        int32_t left = 0, top = 0, right = 0, bottom = 0;
    };

    struct VertexElement
    {
        uint32_t semantic_index = 0; // TEXCOORDn
        Format format = Format::Unknown;
        uint32_t slot = 0;
        uint32_t offset = 0; // bytes
        bool operator==(const VertexElement&) const = default;
    };

    struct PipelineDesc
    {
        const std::vector<uint8_t>* vertex_shader = nullptr;
        const std::vector<uint8_t>* pixel_shader = nullptr;
        std::vector<VertexElement> elements;
        Topology topology = Topology::TriangleList;
        CullMode cull = CullMode::None;
        bool front_ccw = false;
        bool blend = false;
        BlendFactor src = BlendFactor::One, dst = BlendFactor::Zero, src_alpha = BlendFactor::One,
                    dst_alpha = BlendFactor::Zero;
        BlendOp op = BlendOp::Add, op_alpha = BlendOp::Add;
        uint8_t write_mask = 0xF; // RGBA
        Format color_format = Format::R8G8B8A8_UNORM;
        Format depth_format = Format::Unknown; // Unknown: no depth-stencil target
        bool depth_test = false, depth_write = false;
        CompareFunc depth_func = CompareFunc::Always;
        bool depth_clip = true; // false: primitives are not clipped by depth (depth clamped instead)
        bool stencil_test = false;
        StencilFace front, back;
        uint8_t stencil_read_mask = 0xFF, stencil_write_mask = 0xFF;
        // A second colour target (Unknown: none), written without blending, all channels: the
        // per-object motion target (object_motion_shader.h). Bound with SetRenderTargets.
        Format second_format = Format::Unknown;
        // Geometry capture for ray tracing (scene_capture.h): the vertex shader's SV_Position
        // (float4) goes to the stream-output buffer (SetStreamOutput) as triangle-list vertices,
        // 16 bytes each; nothing is rasterized and there is no pixel shader (pixel_shader may be
        // null), no render target and no depth. Cached as the other pipelines are.
        bool stream_output = false;
    };

    class Pipeline
    {
    public:
        virtual ~Pipeline() = default;
    };

    // b0-b3 space4. Previous: a scene draw's previous-frame vertex constants, for the per-object
    // motion shader variants (object_motion_shader.h).
    enum class ConstantBlock : uint8_t { Vertex = 0, Pixel = 1, Shared = 2, Previous = 3 };

    // Temporal upscalers (CLAUDE.md §5.5): one interface over the vendor SDKs, implemented by
    // the backend (the SDKs record into its command lists). Which ones a build has depends on
    // the SDK files fetched by tools/fetch_sdks.py.
    enum class UpscalerKind : uint8_t
    {
        Fsr,  // AMD FSR (FSR SDK / FidelityFX API): FSR 4 on the GPUs that run it, FSR 3.1 elsewhere
        Xess, // Intel XeSS Super Resolution: XMX on Intel Arc, DP4a elsewhere
        Dlss, // NVIDIA DLSS Super Resolution through Streamline: GeForce RTX
    };
    // How far below the display the scene is drawn: Native is the display resolution (native
    // anti-aliasing: DLAA, XeSS AA, FSR at 1x); the others are each vendor's mode of that name.
    enum class UpscalerQuality : uint8_t { Native, Quality, Balanced, Performance, UltraPerformance };
    // Display size / render size of a mode by the ratios FSR and DLSS share (1.5, 1.7, 2, 3).
    // An SDK with ratios of its own (XeSS 1.3 and later) picks its own render size.
    inline float UpscaleRatio(UpscalerQuality quality)
    {
        switch (quality)
        {
        case UpscalerQuality::Quality:
            return 1.5f;
        case UpscalerQuality::Balanced:
            return 1.7f;
        case UpscalerQuality::Performance:
            return 2.0f;
        case UpscalerQuality::UltraPerformance:
            return 3.0f;
        default:
            return 1.0f;
        }
    }
    struct UpscalerDesc
    {
        UpscalerKind kind = UpscalerKind::Fsr;
        UpscalerQuality quality = UpscalerQuality::Native;
        uint32_t render_width = 0, render_height = 0;   // proposed: display size / UpscaleRatio
        uint32_t display_width = 0, display_height = 0; // the output
        // DLSS only: Ray Reconstruction (DLSS's denoiser for ray-traced lighting) in place of
        // Super Resolution, if the GPU has it; it takes the guides in UpscaleParams.
        bool ray_reconstruction = false;
    };
    // One frame's inputs, at render resolution unless noted. Textures are sampled, except
    // output, which needs unordered_access.
    // Low-latency markers (NVIDIA Reflex / PC Latency through Streamline), for the frame with
    // the given VdSwap number. Simulation: the title's game thread, between swaps. Render
    // submit: the command processor executing that frame. Present: the device's present.
    enum class LatencyMarker : uint8_t { SimulationStart, SimulationEnd, RenderSubmitStart, RenderSubmitEnd, PresentStart, PresentEnd };
    enum class LowLatencyMode : uint8_t { Off, On, Boost };

    // The scene camera of the frame, without jitter, for upscalers that take its matrices
    // (DLSS). Column vectors (clip = M * v), stored row by row.
    struct UpscaleCamera
    {
        float view_to_clip[16] = {};
        float clip_to_view[16] = {};
        float clip_to_prev_clip[16] = {}; // identity without history
        float prev_clip_to_clip[16] = {};
        float position[3] = {};           // world space
        float right[3] = {}, up[3] = {}, forward[3] = {}; // unit view axes in world space
    };
    struct UpscaleParams
    {
        Texture* colour = nullptr; // the scene before post-processing and the HUD (LDR)
        Texture* depth = nullptr;  // device depth, R32_FLOAT: 0 near .. 1 at infinity (not inverted)
        Texture* motion = nullptr; // R16G16_FLOAT, pixels, previous - current position, +y down,
                                   // without jitter
        Texture* output = nullptr; // display resolution, same format as colour
        uint32_t render_width = 0, render_height = 0;
        float jitter[2] = {};      // the frame's jitter in pixels (+x right, +y down), as drawn
        float frame_ms = 16.7f;
        float near_plane = 1.0f;   // the far plane is at infinity
        float fov_y = 1.0f;        // radians
        float sharpness = 0.0f;    // 0 = no extra sharpening, up to 1
        bool reset = false;        // no history: first frame, cut, or the inputs changed
        const UpscaleCamera* camera = nullptr;
        uint64_t frame = 0;        // the frame's VdSwap number (Streamline's frame token)
        // Ray Reconstruction's guides (Upscaler::RayReconstruction), at render size: the
        // surfaces' diffuse and specular albedo (RGBA8) and world normal (xyz) with roughness (w).
        Texture* diffuse_albedo = nullptr;
        Texture* specular_albedo = nullptr;
        Texture* normal_roughness = nullptr;
        Texture* specular_hit_distance = nullptr; // optional: R16F, world units (path tracing)
    };
    class Upscaler
    {
    public:
        virtual ~Upscaler() = default;
        virtual const std::string& Name() const = 0; // e.g. "AMD FSR 3.1.6" (the version that runs)
        // The render resolution the upscaler was made for: the proposed one, or the SDK's own
        // optimum for the mode. The inputs of a Dispatch are this size or smaller (dynamic
        // resolution), down to MinRenderSize.
        virtual void RenderSize(uint32_t& width, uint32_t& height) const = 0;
        // The smallest render resolution the SDK takes for this mode and output (dynamic
        // resolution); RenderSize where it takes no other.
        virtual void MinRenderSize(uint32_t& width, uint32_t& height) const = 0;
        // Records the upscale into the current frame. False on failure (logged).
        virtual bool Dispatch(const UpscaleParams& params) = 0;
        // DLSS Ray Reconstruction (UpscalerDesc::ray_reconstruction, and the GPU has it): its
        // Dispatch needs the guides.
        virtual bool RayReconstruction() const { return false; }
    };

    // Frame generation (docs/phase4-modern.md "Frame generation"): the vendor SDK's swap chain
    // presents one or more frames it generates between each two the game renders. AMD FSR
    // Frame Generation and Intel XeSS Frame Generation run on any DirectX 12 GPU (one generated
    // frame per rendered one, more on Intel Arc for XeSS); NVIDIA DLSS Frame Generation needs
    // a GeForce RTX 40 or later (more than one generated frame on an RTX 50).
    enum class FrameGenKind : uint8_t { Off, Fsr, Xess, Dlss };
    // One rendered frame's inputs, from the command processor at the swap (nullptr: a frame
    // without the 3D scene, a menu or a loading screen, when generation pauses). The HUD-less
    // colour is the presented picture's size; depth and motion are at render size, as for
    // UpscaleParams (unjittered motion in pixels, previous - current; depth 0 near .. 1 far,
    // the far plane at infinity). Valid until the frame's present.
    struct FrameGenInputs
    {
        Texture* hudless = nullptr;
        // The HUD's colour and alpha (ElementMasks::UiColourAlpha: the presented picture's
        // colour, alpha 1 on the HUD), the presented picture's size; nullptr: no HUD this frame.
        Texture* ui = nullptr;
        Texture* depth = nullptr;
        Texture* motion = nullptr;
        uint32_t render_width = 0, render_height = 0;
        float jitter[2] = {};
        float frame_ms = 16.7f;
        float near_plane = 1.0f;
        float fov_y = 1.0f;
        bool reset = false;
        const UpscaleCamera* camera = nullptr;
        uint64_t frame = 0; // VdSwap number
    };
    // Measured by the device while frame generation is set (FrameGenerationStats).
    struct FrameGenStats
    {
        uint64_t rendered = 0;  // frames the game presented
        uint64_t displayed = 0; // frames the swap chain presented (rendered + generated), where the SDK reports it
        double latency_ms = 0.0; // average, the last report: a frame's simulation start to its GPU work done
        double present_ms = 0.0; // average time the Present call took (the SDK waits for its previous frame there)
    };

    // A vendor denoiser for ray-traced light, run on its own before the upscaler (CLAUDE.md
    // §5.4): AMD FSR Ray Regeneration, on AMD Radeon RX 9000 series GPUs and later. Implemented
    // by the backend (the SDK records into its command lists). One instance denoises one
    // rectangle of a fixed size and keeps its history.
    struct RayDenoiserDesc
    {
        uint32_t width = 0, height = 0;
        bool specular = false; // a specular signal besides the diffuse one (path tracing)
    };
    // One frame's inputs and outputs, all at the instance's size. Inputs are sampled; outputs
    // need unordered_access.
    struct RayDenoiseParams
    {
        Texture* linear_depth = nullptr;    // R: signed view depth (the z of world_to_view's result)
        Texture* motion = nullptr;          // RG: previous uv - this uv (uv 0-1 over the size); B: previous depth - this depth
        Texture* normals = nullptr;         // RG: octahedral world normal (0-1); B: linear roughness; A: material type / 3
        Texture* diffuse_albedo = nullptr;  // RGB: sqrt of the diffuse albedo
        Texture* specular_albedo = nullptr; // RGB: sqrt of the specular albedo
        Texture* diffuse = nullptr;         // RGB: light without the first surface's albedo; A: hit distance (world units)
        Texture* specular = nullptr;        // likewise (RayDenoiserDesc::specular)
        Texture* diffuse_out = nullptr;     // RGB: denoised (A kept)
        Texture* specular_out = nullptr;
        // Column vectors, stored column by column (as NrdDenoiser::Frame's); not jittered.
        float world_to_view[16] = {};
        float view_to_clip[16] = {};
        float camera_delta[3] = {};         // world: the previous camera position less this one
        float jitter[2] = {};               // pixels
        float depth_min = 0.0f, depth_max = 0.0f; // |depth| outside: left as it is
        uint32_t frame = 0;                 // one more than the last Denoise's, else a reset
        bool reset = false;
    };
    class RayDenoiser
    {
    public:
        virtual ~RayDenoiser() = default;
        virtual const std::string& Name() const = 0; // e.g. "AMD FSR Ray Regeneration 1.2.1"
        // Records the denoiser (a PIX marker around it). False on failure (logged).
        virtual bool Denoise(const RayDenoiseParams& params) = 0;
    };

    // NVIDIA Neural Radiance Cache (NRC SDK 0.16; Device::CreateRadianceCache; D3D12 only:
    // d3d12_radiance_cache.cpp). A small network, trained as the game runs on short path
    // segments the path tracer writes, that predicts the light leaving a point in a direction;
    // the path tracer stops its paths at the cache instead of tracing further bounces
    // (runtime/rt/rt_nrc.h). The tracer's shaders include the SDK's Nrc.hlsli and bind
    // ShaderBuffer(0..5) as ComputeBindings::cache_buffers (u7-u12), the constants Constants()
    // gives (kRadianceCacheConstantsBytes, the SDK's NrcConstants) in their own constants.
    constexpr uint32_t kRadianceCacheConstantsBytes = 96;
    struct RadianceCacheSettings
    {
        uint32_t width = 0, height = 0;            // the frame's pixels (one path each)
        float bounds_min[3] = {}, bounds_max[3] = {}; // world: everything a ray can hit
        float feature_size = 1.0f;                 // world: the smallest detail the cache resolves
        uint32_t max_path_vertices = 4;            // training paths' length
        bool include_direct = false;               // the cache holds direct light too
        bool reset = false;                        // forget what it learnt
    };
    class RadianceCache
    {
    public:
        virtual ~RadianceCache() = default;
        // (Re)makes its buffers when the settings change (a hitch; level loads and resolution
        // changes). False on failure (logged).
        virtual bool Configure(const RadianceCacheSettings& settings) = 0;
        // The training paths' grid (one path each), from the frame's size.
        virtual void TrainingSize(uint32_t& width, uint32_t& height) const = 0;
        // Records the frame's start: closes the last frame (whose commands have been submitted
        // since) and clears the counters. max_radiance: the brightest scene's average radiance.
        virtual bool BeginFrame(float max_radiance) = 0;
        virtual void Constants(void* out) const = 0; // kRadianceCacheConstantsBytes
        // 0 query path info, 1 training path info, 2 training path vertices, 3 query radiance
        // parameters, 4 counters, 5 query radiance (float3: the answers, after QueryAndTrain).
        virtual Buffer* ShaderBuffer(uint32_t index) = 0;
        // Records the network's answers to the frame's queries and its training on the
        // frame's training paths (a PIX marker around it). False on failure (logged).
        virtual bool QueryAndTrain() = 0;
        virtual const std::string& Name() const = 0;
    };

    // Ray tracing (Phase 5, runtime/rt/): DXR 1.1, traced with inline ray queries from compute
    // shaders. On a device without it RayTracingSupported is false and the calls below create
    // nothing and record nothing; the raster path never needs any of it.
    class AccelerationStructure
    {
    public:
        virtual ~AccelerationStructure() = default;
    };
    // A vertex in a stream-output buffer (CreateStreamOutputBuffer): float4 position, then the
    // vertex shader's TEXCOORD0 (float4).
    constexpr uint32_t kCapturedVertexBytes = 32;

    // Non-indexed triangles: vertex_count float3 positions, each at the start of `stride` bytes
    // from `offset` in `vertices`.
    struct RayGeometry
    {
        Buffer* vertices = nullptr;
        uint32_t offset = 0, vertex_count = 0, stride = kCapturedVertexBytes;
        bool opaque = true;
        // Opacity micromaps (DXR 1.2; RenderCaps::omm_on): from `opacity_offset` in `opacity`,
        // one uint32 a triangle, its whole-triangle state (kOpacity*). The triangle's
        // non-opaque hits are then resolved by the hardware where the state is known; unknown
        // ones still reach the shader as candidates.
        Buffer* opacity = nullptr;
        uint32_t opacity_offset = 0;
    };
    // Whole-triangle opacity states (D3D12_RAYTRACING_OPACITY_MICROMAP_STATE, subdivision 0).
    constexpr uint32_t kOpacityTransparent = 0, kOpacityOpaque = 1, kOpacityUnknownTransparent = 2, kOpacityUnknownOpaque = 3;
    struct RayInstance
    {
        AccelerationStructure* blas = nullptr;
        float transform[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0}; // 3x4, row-major
        uint32_t id = 0;     // InstanceID() in shaders (24 bits)
        uint8_t mask = 0xFF; // InstanceInclusionMask
    };
    class ComputePipeline
    {
    public:
        virtual ~ComputePipeline() = default;
    };
    // A compute dispatch's resources, as the shader declares them (compute shaders are HLSL
    // compiled for shader model 6.5):
    //   cbuffer at b0                          constants (copied into the frame's upload memory)
    //   RaytracingAccelerationStructure t0     scene
    //   ByteAddressBuffer t1, t2               buffers[0], buffers[1]
    //   RWTexture2D<float4> u0                 output (a texture made with unordered_access)
    //   RWByteAddressBuffer u6                 output_buffer (a buffer, written)
    //   Texture2D<float4> g_Textures[] : register(t0, space10), SamplerState g_Samplers[] :
    //   register(s0, space11)                  the bindless textures and samplers (TextureIndex,
    //                                          SamplerIndex)
    struct ComputeBindings
    {
        const void* constants = nullptr;
        uint32_t constants_size = 0;
        AccelerationStructure* scene = nullptr;
        Buffer* buffers[2] = {};
        Texture* output = nullptr;            // u0
        Texture* more_outputs[5] = {};        // u1-u5 (RWTexture2D, written; not read back as UAVs)
        Buffer* output_buffer = nullptr;      // u6 (RWByteAddressBuffer, written)
        // u7-u12 (RWStructuredBuffer): a radiance cache's ShaderBuffer(0..5); the dispatch then
        // waits for every earlier write.
        Buffer* cache_buffers[6] = {};
    };

    // A compute shader compiled elsewhere (DXIL, shader model 6.x, for D3D12; SPIR-V for Vulkan,
    // each backend taking its own and failing without it) whose resources are in fixed
    // registers rather than the bindless tables: a denoiser library's own shaders
    // (runtime/rt/rt_denoiser.cpp). It declares
    //   cbuffer at b<constants_register> space<constants_space>         the constants (if any)
    //   SamplerState s<samplers_register + i> space<samplers_space>     static samplers, point or
    //                                                                   linear, clamped
    //   Texture2D t<resources_register>.. space<resources_space>        textures, read
    //   RWTexture2D u<resources_register>.. space<resources_space>      storage textures, written
    struct FixedComputeDesc
    {
        const void* dxil = nullptr;
        size_t dxil_size = 0;
        const void* spirv = nullptr; // the same shader as SPIR-V, where the library has it
        size_t spirv_size = 0;
        const char* name = "";
        uint32_t constants_register = 0, constants_space = 0;
        uint32_t samplers_register = 0, samplers_space = 0, sampler_count = 0;
        bool sampler_linear[4] = {};
        uint32_t resources_register = 0, resources_space = 0;
        uint32_t textures = 0, storage_textures = 0;
        // The SPIR-V's binding numbers: the register plus the shift for its kind (the library's
        // own, as its SPIR-V was compiled with; the set is the space).
        uint32_t spirv_sampler_shift = 0, spirv_texture_shift = 0, spirv_constant_shift = 0, spirv_storage_shift = 0;
    };
    // A dispatch's resources for a FixedComputeDesc pipeline, in register order; every one bound.
    // The storage textures are made with unordered_access. Each dispatch waits for the writes of
    // the dispatches before it.
    struct FixedComputeBindings
    {
        const void* constants = nullptr;
        uint32_t constants_size = 0;
        Texture* const* textures = nullptr;
        uint32_t texture_count = 0;
        Texture* const* storage = nullptr;
        uint32_t storage_count = 0;
    };

    // What the scene's pixel shaders trace when a draw sets SPEC_CONSTANT_RT_REFLECTIONS
    // (xenos_shader_common.h, which declares them): RaytracingAccelerationStructure t0 space5,
    // ByteAddressBuffer t1 and t2 space5 (buffers[0], buffers[1]), cbuffer b5 space4 (constants).
    struct RasterRayBindings
    {
        AccelerationStructure* scene = nullptr;
        Buffer* buffers[2] = {};
        const void* constants = nullptr;
        uint32_t constants_size = 0;
    };

    // A decoded neural texture (Device::DecodeNeuralTexture).
    struct NeuralTextureImage
    {
        uint32_t width = 0, height = 0;
        bool bc7 = false;           // texels: BC7 blocks (16 bytes, rows of width / 4), else RGBA8 rows
        double bc7_psnr = 0.0;      // with bc7: the blocks against the decoded RGBA8 texels, colour channels (dB)
        std::vector<uint8_t> texels;
    };

    class Device
    {
    public:
        virtual ~Device() = default;

        virtual std::string AdapterName() const = 0;
        // What the GPU and API can do (render_caps.h), gathered when the device was created.
        virtual RenderCaps Capabilities() const
        {
            RenderCaps caps;
            caps.adapter = AdapterName();
            return caps;
        }

        // Submit the current frame, with `present` (or black if null) scaled into the window
        // with its aspect ratio kept, and present it. False on failure (logged).
        virtual bool EndFrame(Texture* present, uint32_t sync_interval) = 0;

        // Copy an R8G8B8A8 texture back to the CPU (rows of width * 4 bytes), waiting for the GPU.
        // For tests and debugging; call between frames (after EndFrame).
        virtual bool ReadTexture(Texture& texture, std::vector<uint8_t>& rgba) = 0;
        // Whether ReadTexture also works inside a frame (it submits the frame so far, waits, and
        // reopens it). False: only between frames, so callers read back without waiting instead.
        virtual bool CanReadTextureInFrame() const { return false; }

        // Debugging (--capture-output): write the swap chain's back buffer as the next EndFrame
        // presents it to `path`, exactly as the display receives it (HDR10: PQ-encoded Rec.2020
        // in R10G10B10A2). File: "BBUF", u32 width, u32 height, u32 DXGI format, u32 HDR flag,
        // f32 paper white, f32 peak, then rows of width * 4 bytes. Waits for the GPU.
        virtual void CaptureNextPresent(const std::string& path) = 0;

        // Debug markers around passes (PIX / RenderDoc / Nsight, CLAUDE.md §8).
        virtual void PushMarker(const char* name) = 0;
        virtual void PopMarker() = 0;

        // Resize the back buffers (between frames). False on failure (logged).
        virtual bool Resize(uint32_t width, uint32_t height) = 0;

        // Between frames: checks the display that holds the window again (it moved to another
        // display, or Windows HDR was turned on or off) and switches the output between SDR and
        // HDR10 to match, as DeviceDesc::hdr asks. True when Hdr() changed (logged).
        virtual bool CheckOutput()
        {
            return false;
        }

        // Compile HLSL (XenosRecomp output with xenos_shader_common.h) to this backend's
        // bytecode. Thread-safe. False with the compiler's messages in error.
        virtual bool CompileShader(const std::string& hlsl, bool pixel, std::vector<uint8_t>& bytecode,
                                   std::string& error) = 0;
        // Compile into the backend's disk cache only, ahead of use (shader_prebuild.h): nothing
        // to do if the shader is already cached. Thread-safe. Returns whether it compiled now;
        // false with an empty error if it was cached (or there is no disk cache).
        // Colour transform of the presented picture: a 3x3 matrix (row-major) applied to linear
        // Rec.709 colour; nullptr for none. Render thread, between frames.
        virtual void SetColorMatrix(const float* matrix)
        {
            (void)matrix;
        }
        // The title's gamma ramp: 256 entries of 10-bit red, green and blue (bits 20-29, 10-19, 0-9),
        // applied to the presented picture; nullptr for none. Render thread, between frames.
        virtual void SetGammaRamp(const uint32_t* entries)
        {
            (void)entries;
        }
        // HDR10 output (DeviceDesc::hdr) as it is now: whether the display is in HDR mode and
        // HDR10 is presented, and the levels in use (nits).
        // Automatic peak: the display's, at most this many times paper white (the picture is
        // SDR-mastered; expanding its whites much further is glaring rather than detailed).
        static constexpr float kAutoPeakRatio = 4.0f;
        struct HdrState
        {
            bool active = false;
            float paper_white = 0.0f, peak = 0.0f;
            float display_peak = 0.0f;      // what the display reports
            float auto_paper_white = 0.0f;  // Windows' SDR content brightness
        };
        virtual HdrState Hdr() const
        {
            return {};
        }
        // Changes the HDR10 levels while running (PC Settings > HDR calibration): paper white
        // and peak in nits, 0 = automatic as in DeviceDesc; black: the SDR picture's black
        // point, as a fraction of its code range (> 0 crushes, < 0 lifts; 0 = as the title
        // draws it). The HDR10 metadata follows. No effect on SDR output. Render thread.
        virtual void SetHdrLevels(float paper_white_nits, float peak_nits, float black)
        {
            (void)paper_white_nits, (void)peak_nits, (void)black;
        }
        // The calibration marks over the picture (HDR10 only): a mark at the peak level on a
        // field the display clips, and one just above black on black. Render thread.
        virtual void SetHdrTestPattern(bool on)
        {
            (void)on;
        }
        virtual bool PrecompileShader(const std::string& hlsl, bool pixel, std::string& error)
        {
            (void)hlsl, (void)pixel, (void)error;
            return false;
        }

        // Resources. The bindless index of a (texture, swizzle) view or of a sampler is what
        // shaders receive in the shared constants; index 0 is a black texture and a
        // point-clamp sampler. Textures must outlive the frames that use them.
        virtual std::unique_ptr<Texture> CreateTexture(const TextureDesc& desc) = 0;
        // Replace one slice (a 3D texture's depth slice or a cube face, 0 for 2D textures) of one mip level.
        virtual void UploadTexture(Texture& texture, const void* data, uint32_t row_pitch, uint32_t slice = 0, uint32_t mip = 0) = 0;
        // Bindless index of a view of the texture (for a depth-stencil texture: its depth plane,
        // as red).
        virtual uint32_t TextureIndex(Texture& texture, const Swizzle& swizzle) = 0;
        virtual uint32_t SamplerIndex(const SamplerDesc& desc) = 0;
        virtual std::unique_ptr<Buffer> CreateBuffer(uint32_t size, const char* name) = 0;
        // A buffer from shared memory, for ones made and dropped by the thousand (the guest buffer
        // cache). Its first contents are undefined: write what is read.
        virtual std::unique_ptr<Buffer> CreatePooledBuffer(uint32_t size, const char* name) { return CreateBuffer(size, name); }
        // Replace size bytes at offset (copied through the frame's upload memory, ordered with
        // the draws recorded around it).
        virtual void UploadBuffer(Buffer& buffer, uint32_t offset, const void* data, uint32_t size) = 0;
        virtual std::unique_ptr<Pipeline> CreatePipeline(const PipelineDesc& desc) = 0;

        // Render target operations.
        // Clears the whole texture, or rect of it.
        virtual void ClearTexture(Texture& target, const float rgba[4], const Rect* rect = nullptr) = 0;
        virtual void ClearDepth(Texture& depth, float value, uint8_t stencil, const Rect* rect = nullptr) = 0;
        virtual void CopyTexture(Texture& dst, uint32_t dst_x, uint32_t dst_y, Texture& src, uint32_t src_x,
                                 uint32_t src_y, uint32_t width, uint32_t height) = 0;
        // The stencil of a depth-stencil texture (D32_FLOAT_S8) into an R8_UNORM texture of the
        // same size, byte for byte: sampled, it reads stencil / 255 (depth resolves).
        virtual void CopyStencil(Texture& dst, Texture& depth_stencil) = 0;

        // Draw state and draws. Data passed by pointer is copied into the frame's upload memory.
        virtual void SetRenderTarget(Texture& target, Texture* depth = nullptr) = 0;
        // Two colour targets of the same size (pipelines with a second_format).
        virtual void SetRenderTargets(Texture& target, Texture& second, Texture* depth) = 0;
        // The depth of what is nearest and farthest: 1 and 0 turn the depth around
        virtual void SetViewport(float x, float y, float width, float height, float nearest = 0.0f, float farthest = 1.0f) = 0;
        virtual void SetScissor(int32_t left, int32_t top, int32_t right, int32_t bottom) = 0;
        virtual void SetPipeline(Pipeline& pipeline) = 0;
        virtual void SetStencilRef(uint8_t ref) = 0;
        virtual void SetConstants(ConstantBlock block, const void* data, uint32_t size) = 0;
        virtual void SetVertexBuffer(uint32_t slot, const void* data, uint32_t size, uint32_t stride) = 0;
        virtual void SetIndexBuffer(const void* data, uint32_t size, bool index32) = 0;
        virtual void SetVertexBuffer(uint32_t slot, Buffer& buffer, uint32_t offset, uint32_t size, uint32_t stride) = 0;
        virtual void SetIndexBuffer(Buffer& buffer, uint32_t offset, uint32_t size, bool index32) = 0;
        // first_vertex / base_vertex are added to the generated or fetched index.
        virtual void Draw(uint32_t vertex_count, uint32_t first_vertex = 0) = 0;
        virtual void DrawIndexed(uint32_t index_count, int32_t base_vertex = 0) = 0;

        // The next Draw or DrawIndexed counts the pixels that pass its depth test, under a tag of
        // the caller's (at most kCountsPerFrame draws a frame; more are drawn uncounted).
        // PixelsCounted: what was counted under a tag in the newest frame that the GPU has
        // finished (or in the part of a frame that a ReadTexture finished). False: nothing was
        // counted there under it, or the backend cannot count.
        static constexpr uint32_t kCountsPerFrame = 64;
        virtual void CountPixels(uint64_t tag) { (void)tag; } // VERIFIED_NOOP: PixelsCounted says that nothing was counted
        virtual bool PixelsCounted(uint64_t tag, uint64_t& pixels) const
        {
            (void)tag, (void)pixels;
            return false;
        }

        // Overlay drawn over the presented picture (runtime/gpu/perf_overlay.h), with Dear
        // ImGui: its context is current on the calling thread (the GPU thread). InitOverlay
        // once; BeginOverlayFrame before each ImGui::NewFrame (sets the display size to the
        // window's); SetOverlay hands the next EndFrame the frame's draw data (nullptr: none).
        // HDR10 output places the overlay's colours at paper white. Backends without one
        // return false from InitOverlay.
        virtual bool InitOverlay() { return false; }
        virtual void BeginOverlayFrame() {}
        virtual void SetOverlay(ImDrawData* draw_data) { (void)draw_data; }

        // Asynchronous file reads (DirectStorage on D3D12), or nullptr if this build or system
        // has none (logged). Used for /mods/ texture packs (material_overrides.h).
        virtual std::unique_ptr<FileStreamer> CreateFileStreamer() { return nullptr; }

        // A temporal upscaler, or nullptr if this build or GPU has none of that kind (logged).
        virtual std::unique_ptr<Upscaler> CreateUpscaler(const UpscalerDesc& desc)
        {
            (void)desc;
            return nullptr;
        }
        // FSR Ray Regeneration, or nullptr (error set) if this build, driver or GPU has none.
        virtual std::unique_ptr<RayDenoiser> CreateRayDenoiser(const RayDenoiserDesc& desc, std::string& error)
        {
            (void)desc;
            error = "this backend has no ray denoiser";
            return nullptr;
        }
        // The NVIDIA Neural Radiance Cache; nullptr (error set) without it in the build, without
        // its DLLs, or where the GPU or driver refuses it.
        virtual std::unique_ptr<RadianceCache> CreateRadianceCache(std::string& error)
        {
            error = "this backend has no Neural Radiance Cache";
            return nullptr;
        }
        // NVIDIA Neural Texture Compression (material overrides' <identity>.ntc): decodes an
        // NTC texture set's first texture, top level, on the GPU (inference on load) and waits
        // for it. With bc7 (and both sizes a multiple of 4) the decoded texels are then encoded
        // to BC7 on the GPU too, which is what the texture keeps in video memory: out.bc7 says
        // which it got. false (error set) without LibNTC or on a bad file.
        // Makes the decoder and its pipelines ahead of the first .ntc file, in the background, so
        // the first texture does not wait for them (a driver compiles the BC7 encoder once, in
        // seconds). Backends without a decoder ignore it.
        virtual void PrepareNeuralTextures(bool bc7) { (void)bc7; }
        virtual bool DecodeNeuralTexture(const void* data, size_t size, bool bc7, NeuralTextureImage& out, std::string& error)
        {
            (void)data, (void)size, (void)bc7, (void)out;
            error = "this backend has no Neural Texture Compression decoder";
            return false;
        }

        // Low latency (NVIDIA Reflex through Streamline, or AMD Anti-Lag 2, which has no markers
        // and no Boost). Backends without either ignore these:
        // there is then nothing to mark or wait for. Thread safe, except that SetLowLatency and
        // LatencySleep must come from one thread (the game thread). LatencySleep: at the start
        // of a frame's simulation, may wait so that the CPU does not run ahead of the GPU.
        virtual bool LowLatencyAvailable() const { return false; }
        // Writes the pipeline cache and its manifest now, if they changed (they are otherwise
        // written every 300 frames). Called from Kernel::EndProcess's exit hook, on another
        // thread than the renderer's: implementations take their cache locks.
        virtual void SaveCaches() {}
        virtual void SetLowLatency(LowLatencyMode mode) { (void)mode; }               // VERIFIED_NOOP: no low-latency SDK
        virtual void LatencySleep(uint64_t frame) { (void)frame; }                    // VERIFIED_NOOP: no low-latency SDK
        virtual void MarkLatency(LatencyMarker marker, uint64_t frame) { (void)marker, (void)frame; } // VERIFIED_NOOP: as above
        // Element masks (element_masks.h): the frame's colour without the HUD, for frame
        // features that take it (Streamline's kBufferTypeHUDLessColor). Backends without
        // Streamline ignore it.
        virtual void TagHudLessColour(Texture& colour, uint64_t frame) { (void)colour, (void)frame; } // VERIFIED_NOOP: no Streamline

        // Frame generation (FrameGenKind). FrameGenerationMax: the most frames presented per
        // rendered one with that SDK on this GPU (2 = one generated frame), 0 where it is not
        // available (the reason logged once at start). SetFrameGeneration: between frames (GPU
        // thread); remakes the swap chain with the SDK's (factor 1 or kind Off: the plain swap
        // chain); false, with the plain swap chain kept, where it cannot (logged). Backends
        // without frame generation have none (Vulkan: the pinned SDKs are DirectX 12 only).
        virtual uint32_t FrameGenerationMax(FrameGenKind kind) const { (void)kind; return 0; }
        virtual bool SetFrameGeneration(FrameGenKind kind, uint32_t factor) { return kind == FrameGenKind::Off || factor < 2; }
        virtual FrameGenKind FrameGeneration() const { return FrameGenKind::Off; }
        // This frame's inputs (before EndFrame; nullptr pauses generation for the frame).
        virtual void SetFrameGenerationInputs(const FrameGenInputs* inputs) { (void)inputs; } // VERIFIED_NOOP: no frame generation
        // Counters since the last call (GPU thread); false without frame generation.
        virtual bool TakeFrameGenerationStats(FrameGenStats& stats) { (void)stats; return false; }

        // Ray tracing (see AccelerationStructure above). Stream output: a buffer the capture
        // pipelines (PipelineDesc::stream_output) write to, also readable as RayGeometry and as
        // a compute ByteAddressBuffer. SetStreamOutput binds it for the draws that follow (each
        // draw's vertices after the previous draw's); reset starts again at offset 0; nullptr
        // unbinds.
        virtual bool RayTracingSupported() const { return false; }
        virtual std::unique_ptr<Buffer> CreateStreamOutputBuffer(uint32_t size, const char* name)
        {
            (void)size, (void)name;
            return nullptr;
        }
        virtual void SetStreamOutput(Buffer* buffer, bool reset) { (void)buffer, (void)reset; } // VERIFIED_NOOP: no ray tracing
        // Whether the scene's pixel shaders can trace rays (shader model 6.5), and their bindings
        // for the rest of the frame (nullptr: none; every frame starts with none).
        virtual bool RasterRayQueries() const { return false; }
        virtual void SetRasterRayBindings(const RasterRayBindings* bindings) { (void)bindings; } // VERIFIED_NOOP: no ray tracing
        virtual std::unique_ptr<AccelerationStructure> CreateAccelerationStructure(const char* name)
        {
            (void)name;
            return nullptr;
        }
        // (Re)build, recorded into the current frame (PIX markers "BLAS build", "TLAS build").
        // fast_build: rebuilt every frame (PREFER_FAST_BUILD) rather than built once and traced
        // often (PREFER_FAST_TRACE). False on failure (logged).
        virtual bool BuildBottomLevel(AccelerationStructure& blas, const std::vector<RayGeometry>& geometry, bool fast_build)
        {
            (void)blas, (void)geometry, (void)fast_build;
            return false;
        }
        virtual bool BuildTopLevel(AccelerationStructure& tlas, const std::vector<RayInstance>& instances)
        {
            (void)tlas, (void)instances;
            return false;
        }
        // Copies size bytes from src to dst, recorded into the current frame (the ray tracing
        // scene keeps captured geometry this way).
        virtual void CopyBuffer(Buffer& dst, uint32_t dst_offset, Buffer& src, uint32_t src_offset, uint32_t size)
        {
            (void)dst, (void)dst_offset, (void)src, (void)src_offset, (void)size; // VERIFIED_NOOP: no ray tracing
        }
        // Reads a 2D texture back without waiting: RequestRead records the copy into the current
        // frame and returns a ticket (0 if it cannot); FetchRead returns false until the GPU has
        // passed that frame, then fills data (rows of width * the format's texel size, no padding)
        // once and forgets the ticket.
        virtual uint64_t RequestRead(Texture& texture)
        {
            (void)texture;
            return 0;
        }
        virtual bool FetchRead(uint64_t ticket, std::vector<uint8_t>& data)
        {
            (void)ticket, (void)data;
            return false;
        }
        // A ray generation shader (DXR 1.2 Shader Execution Reordering, RenderCaps::ser_on): HLSL
        // for a shader model 6.9 library whose `main` is [shader("raygeneration")], reading the
        // registers of ComputeBindings as a compute shader does; it traces inline only (no hit
        // groups or miss shaders). Run by DispatchRays, one thread a ray (width x height).
        virtual std::unique_ptr<ComputePipeline> CreateRayGenPipeline(const std::string& hlsl, const char* name, std::string& error)
        {
            (void)hlsl, (void)name;
            error = "no ray generation pipelines on this device";
            return nullptr;
        }
        virtual void DispatchRays(ComputePipeline& pipeline, const ComputeBindings& bindings, uint32_t width, uint32_t height)
        {
            (void)pipeline, (void)bindings, (void)width, (void)height; // VERIFIED_NOOP: no pipeline is made without CreateRayGenPipeline
        }
        // A compute shader for shader model 6.10 with the LinAlg matrix API (dx/linalg.h; the
        // registers of ComputeBindings): compiled whatever the GPU (dxil_bytes: its size, 0 if
        // it did not compile), a pipeline only where RenderCaps::Neural; else nullptr and why.
        virtual std::unique_ptr<ComputePipeline> CreateLinAlgComputePipeline(const std::string& hlsl, const char* name, std::string& error,
                                                                             size_t* dxil_bytes = nullptr)
        {
            (void)hlsl, (void)name;
            if (dxil_bytes != nullptr)
                *dxil_bytes = 0;
            error = "no shader model 6.10 on this device";
            return nullptr;
        }
        virtual std::unique_ptr<ComputePipeline> CreateComputePipeline(const std::string& hlsl, const char* name, std::string& error)
        {
            (void)hlsl, (void)name;
            error = "no compute shaders on this device";
            return nullptr;
        }
        virtual void Dispatch(ComputePipeline& pipeline, const ComputeBindings& bindings, uint32_t x, uint32_t y, uint32_t z)
        {
            (void)pipeline, (void)bindings, (void)x, (void)y, (void)z; // VERIFIED_NOOP: no compute pipelines
        }
        // Precompiled compute shaders with fixed bindings (FixedComputeDesc); nullptr (error set)
        // if the device has none.
        virtual std::unique_ptr<ComputePipeline> CreateFixedComputePipeline(const FixedComputeDesc& desc, std::string& error)
        {
            (void)desc;
            error = "no precompiled compute shaders on this device";
            return nullptr;
        }
        virtual void DispatchFixed(ComputePipeline& pipeline, const FixedComputeBindings& bindings, uint32_t x, uint32_t y, uint32_t z)
        {
            (void)pipeline, (void)bindings, (void)x, (void)y, (void)z; // VERIFIED_NOOP: no such pipelines (creation fails)
        }

        // The GPU time of the last frame whose work has completed, in milliseconds (timestamps
        // at the start and end of the frame's command list); 0 if not known.
        virtual float GpuFrameMs() const { return 0.0f; }
        // Time spent making compute pipelines (CreateComputePipeline, CreateFixedComputePipeline)
        // since the last call, and how many were made: the stutter the pipeline cache removes.
        // GPU thread.
        virtual void TakeComputeWork(double& ms, uint32_t& count)
        {
            ms = 0;
            count = 0;
        }

        // Video memory in use by this process and the budget the OS gives it (bytes, the
        // adapter's local memory). False if unknown.
        virtual bool QueryVideoMemory(uint64_t& used, uint64_t& budget)
        {
            (void)used, (void)budget;
            return false;
        }
    };

    // RAII debug marker: the RHI-level PIXScopedEvent.
    class ScopedMarker
    {
    public:
        ScopedMarker(Device& device, const char* name) : m_device(device) { m_device.PushMarker(name); }
        ~ScopedMarker() { m_device.PopMarker(); }
        ScopedMarker(const ScopedMarker&) = delete;
        ScopedMarker& operator=(const ScopedMarker&) = delete;

    private:
        Device& m_device;
    };

    enum class Backend
    {
        D3D12,  // primary (Windows)
        Vulkan, // Phase 6 (runtime/gpu/vulkan/, docs/phase6-vulkan.md)
    };

    struct DeviceDesc
    {
        NativeWindow window;
        uint32_t width = 0, height = 0;
        bool validation = false; // backend debug/validation layer (D3D12 debug layer, Vulkan validation layers)
        bool gpu_based_validation = false; // and its GPU-based validation (slow; implies validation)
        bool streamline = true;  // NVIDIA Streamline (DLSS) on NVIDIA GPUs, when the build has it
        // Folder for the backend's on-disk shader and pipeline caches (created if missing);
        // empty: no disk cache.
        std::string cache_dir;
        // HDR10 output (Phase 4): when the window's display is in HDR mode the swap chain is
        // 10-bit ST.2084 / Rec.2020 and the present pass expands the title's SDR picture
        // (paper_white_nits for SDR white, highlights up to peak_nits). 0 = automatic: paper
        // white from Windows' SDR content brightness, peak from the display's reported peak
        // (capped at 4x paper white). Otherwise SDR, logged.
        bool hdr = false;
        float peak_nits = 0.0f, paper_white_nits = 0.0f;
    };

    // Create a device of the given backend (rhi.cpp). Returns nullptr on failure (logged).
    std::unique_ptr<Device> CreateDevice(Backend backend, const DeviceDesc& desc);
}
