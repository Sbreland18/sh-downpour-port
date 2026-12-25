#pragma once
// Ray tracing scene (Phase 5, docs/phase5-rt.md): each frame's captured scene geometry
// (runtime/gpu/scene_capture.h) becomes a bottom-level acceleration structure (all opaque
// triangles, world space relative to the eye, rebuilt every frame) under a one-instance
// top-level structure. Everything goes through the RHI (rhi.h, Rhi::AccelerationStructure);
// the D3D12 calls are in runtime/gpu/d3d12/.
//
// Debug views (--rt-view, CLAUDE.md §8): a compute pass traces one ray per pixel from the eye
// through the scene and shows what it hit, to compare with the rasterised frame:
//   normals  the hit triangle's world normal, facing the eye, as n * 0.5 + 0.5 (the scene
//            buffers' normals view, --scene-view normals, uses the same colours)
//   depth    view distance on the scene buffers' log scale (white at the near plane, black at
//            4096 units and for misses)
//   draws    a colour per captured draw (which triangles came from which draw)
//   lights   the frame's lights (Video::SceneLight) on the traced geometry, with traced
//            shadows: each light but the directional one lights what it reaches within its
//            radius, NdotL and a (1 - d / radius)^2 falloff, spot projectors in a round cone
//            (their textures are not sampled), plus a dot at each light's position; to check
//            the light list against the frame
//   cache    the static geometry cache only (instance mask 4), on the depth view's scale in
//            orange: what is kept
//   behind   the cache view looking the other way (the view mirrored), to see that what was
//            kept stays in the structures when it is off screen

#include "rt_linalg.h"
#include "rt_nrc.h"
#include "rhi.h"
#include "rt_denoiser.h"
#include "scene_capture.h"

#include <memory>
#include <unordered_map>

class RtScene final : public SceneObserver
{
public:
    enum class DebugView : uint8_t { Off, Normals, Depth, Draws, Lights, Cache, Behind, Nrc, Sun, Materials };
    static bool ParseDebugView(const char* text, DebugView& out);
    static float FarPlane(const Video::SceneCamera& camera);

    // device must outlive this; false (logged) if it has no ray tracing.
    explicit RtScene(Rhi::Device& device) : m_device(device) {}
    // Ray tracing runs when the device has it and the rendering tier is not the raster
    // baseline (runtime/gpu/render_caps.h).
    // SM 6.10 LinAlg ran and checked out on this GPU (rt_linalg.h).
    bool NeuralReady() const { return m_linalg.Ready(); }
    bool Available() const { return m_device.RayTracingSupported() && Rhi::ActiveTier() != Rhi::RenderTier::Raster; }
    void SetDebugView(DebugView view) { m_view = view; }
    // The static geometry cache (below; graphics.ini RtStaticCache). On by default.
    void SetStaticCache(bool on) { m_static_cache = on; }
    // Off-screen alpha-tested casters (below; graphics.ini RtOffscreenFoliage). Off by default;
    // needs the static cache, whose bounds it uses.
    void SetKeptCasters(bool on) { m_keep_casters = on; }
    // ReSTIR GI for TraceIndirect (below; graphics.ini RtRestir).
    void SetRestir(bool on) { m_restir = on; }
    // NRD ReBLUR on ReSTIR GI's light (below; graphics.ini RtNrd).
    void SetNrd(bool on) { m_nrd = on; }
    // Path tracing (graphics.ini RtPathTracing, RtBounces; docs/phase5-rt.md "Path tracing"):
    // ReSTIR GI with paths of `bounces` diffuse bounces and each pixel's specular lobe; 0 off.
    void SetPathTracing(uint32_t bounces) { m_path_bounces = bounces; }
    // The Neural Radiance Cache with path tracing (graphics.ini RtNrc; rt_nrc.h).
    void SetNrc(bool on) { m_nrc_wanted = on; }
    // Its tuning: the average radiance of a bright scene, and the smallest detail it resolves
    // (world units). Applied when the cache is next made (a start, a resize or a move).
    void SetNrcTuning(float max_radiance, float feature_size)
    {
        m_nrc_max_radiance = max_radiance;
        m_nrc_feature_size = feature_size;
    }
    // Soft shadows (graphics.ini RtSoftShadows, RtLightRadius): lights taken as discs of this
    // radius in world units, one ray a pixel, denoised by NRD SIGMA. 0: hard shadows.
    void SetSoftShadows(float light_radius) { m_soft_radius = light_radius; }

    void OnFrameEnd() override { NrcFinish(); }
    Rhi::Texture* OnSceneCaptured(const CapturedScene& scene) override;
    // Ray-traced shadows: rays from each pixel of the rectangle to the light, through the last
    // frame's acceleration structures (this frame's are built at its swap, after its lights
    // are drawn), so moving objects' shadows are one frame late.
    Rhi::Texture* TraceShadows(const TraceQuery& query) override;
    // Ray-traced ambient occlusion: per pixel of the rectangle, how open its hemisphere is.
    Rhi::Texture* TraceAmbientOcclusion(const TraceQuery& query) override;
    // Ray-traced global illumination: one bounce of the last frame's lights (the hit table's),
    // with the occlusion from the same rays if asked for.
    Rhi::Texture* TraceIndirect(const TraceQuery& query, bool occlusion) override;
    // Ray-traced reflections from the scene's pixel shaders (xenos_shader_common.h): the last
    // frame's structures, vertices and hit table.
    bool ReflectionBindings(const ReflectionQuery& query, Rhi::RasterRayBindings& bindings) override;
    // DLSS Ray Reconstruction's guides, written by TraceIndirect (ReSTIR's resolve) for queries
    // with guides set.
    bool GetRayReconstructionGuides(uint32_t width, uint32_t height, RayReconstructionGuides& out) override;

private:
    Rhi::Texture* DrawDebugView(const CapturedScene& scene);
    void BuildHitTable(const CapturedScene& scene);

    // Reflection rays start this far from the surface (units: the structures are a frame old
    // and the surface's position comes from its depth) and end this far away (then the cube map).
    static constexpr float kReflectionStart = 0.05f, kReflectionLength = 500.0f;
    // Directional lights' shadow rays aim at a point this far back along the light's way.
    static constexpr float kSunDistance = 1.0e6f;
    std::unique_ptr<Rhi::Buffer> m_hit_table;
    Rhi::Buffer* m_hit_vertices = nullptr; // the renderer's capture buffer the structures were built from
    uint32_t m_hit_draws = 0, m_hit_draws_at = 0, m_hit_lights = 0, m_hit_lights_at = 0;
    struct ReflectionConstants // xenos_shader_common.h, RayConstants
    {
        float clip_to_world[16];
        float screen[4];
        float footprint[4];
        uint32_t info[4];
    } m_reflection_constants{};
    uint64_t m_reflection_frames = 0;

    Rhi::Device& m_device;
    DebugView m_view = DebugView::Off;
    std::unique_ptr<Rhi::AccelerationStructure> m_blas, m_blas_alpha, m_tlas; // opaque (mask 1), alpha-tested (2)
    std::vector<uint32_t> m_geometry_starts; // per instance's geometries: the first triangle in the positions
    std::unique_ptr<Rhi::Buffer> m_view_data; // Draws view: each draw's first triangle; Lights view: the lights
    std::unique_ptr<Rhi::ComputePipeline> m_view_pipeline;
    bool m_view_failed = false;
    std::unique_ptr<Rhi::Texture> m_output;
    uint64_t m_frames = 0;
    // The last built structures: whether there are any, and the eye their positions are
    // relative to.
    bool m_built = false;
    double m_built_eye[3] = {};
    // A compute pass over a rectangle of the scene's depth (TraceShadows, TraceAmbientOcclusion,
    // TraceIndirect; the last also reads the hit table).
    struct TracePass
    {
        std::unique_ptr<Rhi::ComputePipeline> pipeline;
        bool failed = false;
        std::unique_ptr<Rhi::Texture> output;
        uint64_t queries = 0;
    } m_shadow_pass, m_ao_pass, m_gi_pass;
    // ReSTIR GI (docs/phase5-rt.md "ReSTIR GI"): TraceIndirect's light from one new bounce
    // sample a pixel each frame, reused from the pixel's reservoir of the last frame (temporal)
    // and from its neighbours' (spatial). Two passes; the reservoirs (three float4 a pixel)
    // are kept a frame, so the pair of sets swaps at each frame's first query (a frame's tiles
    // each query their rectangle).
    static constexpr uint32_t kRestirNeighbours = 5, kRestirRadius = 24, kRestirHistory = 20;
    Rhi::Texture* TraceRestir(const TraceQuery& query, bool occlusion);
    bool m_restir = true;
    uint32_t m_path_bounces = 0;
    TracePass m_restir_sample, m_restir_resolve;
    // SM 6.10 LinAlg (rt_linalg.h): checked at the first ray-traced frame; the neural features
    // gate on it.
    LinAlgCheck m_linalg;
    // The sample pass as a ray generation shader with Shader Execution Reordering (RtSer,
    // RenderCaps::ser_on), when it builds.
    std::unique_ptr<Rhi::ComputePipeline> m_restir_sample_ser;
    bool m_ser_tried = false;
    // The Neural Radiance Cache (RtNrc; rt_nrc.h): made at the first path-traced query.
    // NrcTile starts the frame's cache work (first tile) and traces the tile's training paths;
    // NrcFinish (at the swap) asks the cache and resolves its light for the next frame.
    static constexpr float kNrcBounds = 256.0f; // metres each way from the centre
    float m_nrc_max_radiance = 1.0f; // SetNrcTuning
    float m_nrc_feature_size = 2.0f;
    bool NrcTile(void* restir_constants, Rhi::ComputeBindings& bind, uint32_t width, uint32_t height);
    void NrcFinish();
    // --rt-view nrc: the cache light (tone-mapped, x4), dark violet where a pixel has none.
    Rhi::Texture* DrawNrcView(const CapturedScene& scene);
    std::unique_ptr<Rhi::ComputePipeline> m_nrc_view_pipeline;
    bool m_nrc_wanted = false, m_nrc_failed = false, m_nrc_configured = false;
    std::unique_ptr<Rhi::RadianceCache> m_nrc;
    TracePass m_nrc_clear_query, m_nrc_clear_training, m_nrc_training, m_nrc_resolve, m_restir_sample_nrc;
    std::unique_ptr<Rhi::ComputePipeline> m_restir_sample_ser_nrc;
    bool m_ser_nrc_tried = false;
    std::unique_ptr<Rhi::Texture> m_nrc_light, m_nrc_distance;
    uint32_t m_nrc_constants[24] = {};
    uint32_t m_nrc_width = 0, m_nrc_height = 0;
    double m_nrc_center[3] = {};
    uint64_t m_nrc_frame = UINT64_MAX;       // the frame whose cache work is open
    uint64_t m_nrc_skip_frame = UINT64_MAX;  // the frame m_nrc_skip is for
    int32_t m_nrc_skip[4] = {};              // this frame's earlier NRC tiles, as one rectangle (g_NrcSkip)
    uint64_t m_nrc_light_frame = UINT64_MAX; // the frame m_nrc_light holds
    uint64_t m_nrc_frames = 0;
    std::unique_ptr<Rhi::Texture> m_reservoirs[2][3], m_restir_info;
    uint32_t m_restir_set = 0;          // the set this frame writes
    uint64_t m_restir_frame = UINT64_MAX; // m_frames at the last query
    bool m_restir_history = false;      // the other set holds the last frame's reservoirs
    Video::SceneCamera m_restir_camera, m_restir_camera_prev; // of m_restir_frame, and of the frame before
    // NRD ReBLUR (docs/phase5-rt.md "Denoising"): the resolve pass writes NRD's inputs for the
    // query's rectangle, NrdDiffuse denoises them, and a composite pass applies the textures.
    // One denoiser per rectangle (the frame's tiles), each with its own history; those not
    // queried for kNrdTileFrames frames are freed.
    static constexpr uint32_t kNrdTiles = 6;
    static constexpr uint64_t kNrdTileFrames = 120;
    struct NrdTile
    {
        uint32_t rect[4] = {};
        uint32_t width = 0, height = 0; // of the depth it is a part of
        std::unique_ptr<NrdDenoiser> nrd;
        uint64_t frame = UINT64_MAX;    // m_frames when it last ran
    };
    NrdTile* NrdTileFor(const uint32_t (&rect)[4], uint32_t width, uint32_t height, NrdDenoiser::Kind kind);
    std::vector<NrdTile> m_nrd_tiles;
    TracePass m_restir_resolve_nrd, m_nrd_composite;
    // Path tracing: diffuse and specular denoised apart (ReBLUR diffuse and specular).
    TracePass m_restir_resolve_nrd_spec, m_nrd_composite_spec;
    // DLSS Ray Reconstruction (TraceQuery::guides): the resolve also writes its guides.
    TracePass m_restir_resolve_rr;
    std::unique_ptr<Rhi::Texture> m_rr_albedo, m_rr_normal, m_rr_specular, m_rr_hit_distance;
    bool m_nrd = false, m_nrd_failed = false;
    [[maybe_unused]] bool m_nrd_checked = false; // NRD builds only
    // AMD FSR Ray Regeneration (TraceQuery::ray_regeneration; docs/phase5-rt.md "FSR Ray
    // Regeneration"): as NRD, one denoiser per tile with its own history and inputs, freed
    // after kNrdTileFrames frames unused. m_fsr_failed (the GPU has none, or it failed): NRD.
    struct FsrTile
    {
        uint32_t rect[4] = {};
        uint32_t width = 0, height = 0; // of the depth it is a part of
        bool specular = false;
        std::unique_ptr<Rhi::RayDenoiser> denoiser;
        std::unique_ptr<Rhi::Texture> motion, diffuse, specular_in, normals, depth, diffuse_albedo, specular_albedo;
        std::unique_ptr<Rhi::Texture> diffuse_out, specular_out;
        uint64_t frame = UINT64_MAX; // m_frames when it last ran
        uint32_t index = 0;          // its frame number (the denoiser's)
    };
    FsrTile* FsrTileFor(const uint32_t (&rect)[4], uint32_t width, uint32_t height, bool specular);
    std::vector<FsrTile> m_fsr_tiles;
    TracePass m_fsr_resolve, m_fsr_resolve_spec, m_fsr_albedo, m_fsr_albedo_spec, m_fsr_composite, m_fsr_composite_spec;
    bool m_fsr_failed = false;
    // Soft shadows (TraceShadows with TraceQuery::soft): the penumbra pass writes SIGMA's
    // inputs for the light's rectangle, one SIGMA instance (no history) denoises it, and the
    // apply pass blends it with the light's own history (ShadowHistory) and writes the fraction
    // blocked into the full-size mask. nullptr: use hard shadows.
    Rhi::Texture* TraceSoftShadows(const TraceQuery& query, const float (&params)[4]);
    float m_soft_radius = 0.0f;
    TracePass m_soft_shadow_pass, m_shadow_apply_pass;
    std::unique_ptr<NrdDenoiser> m_sigma;
    bool m_sigma_failed = false;
    [[maybe_unused]] uint64_t m_soft_queries = 0; // NRD builds only
    // A light's soft shadow of the last frames (red: lit, green: the frame it was written,
    // modulo 255, as n / 255), found again by the light's position. Two full-size R8G8
    // textures (2 x 2.5 MB at 1728x720): each frame's queries of the light (one per tile) read
    // the last frame's and write this frame's. Those not used for kShadowHistoryFrames frames
    // are freed; at most kShadowHistories (the least recently used is recycled).
    static constexpr size_t kShadowHistories = 8;
    static constexpr uint64_t kShadowHistoryFrames = 30;
    struct ShadowHistory
    {
        float position[3] = {};
        uint64_t frame = UINT64_MAX, prev_frame = UINT64_MAX; // m_frames of the two textures' writes
        std::unique_ptr<Rhi::Texture> texture[2];
        uint32_t current = 0;           // the texture this frame writes (frame's)
        Video::SceneCamera camera_prev; // the camera of prev_frame
        Video::SceneCamera camera;      // of frame
    };
    std::vector<ShadowHistory> m_shadow_history;
    [[maybe_unused]] uint64_t m_shadow_history_used = 0; // NRD builds only
    [[maybe_unused]] uint64_t m_shadow_history_queries = 0;
    // Static geometry cache (docs/phase5-rt.md "Static geometry cache"). The frame's BVH holds
    // only what the camera drew, so geometry off screen casts no shadow. Every frame a compute
    // pass finds each captured draw's world bounds, read back a few frames later. An opaque draw,
    // by its cache key (CapturedDraw::cache_key: its identity, and for a shared mesh's
    // placements their order in the frame), whose bounds stayed put for kStaticFrames frames is
    // copied out of the capture
    // buffer into a chunk (the frame's new such draws) with its own BLAS, built once for
    // tracing, and placed in the TLAS (instance mask 4) every frame after, on screen or not, for
    // the rays that only ask whether something is there (shadows, AO, GI's shadow rays). It is
    // dropped when its bounds change (it moved), when its bounds are well inside the view for
    // kEvictFrames frames in which it is not drawn (it went away), when the cache is over
    // kCacheBytes (the chunks seen least recently), and on a jump in time or place.
    static constexpr uint32_t kStaticFrames = 30, kEvictFrames = 3, kChunkDraws = 256, kChunkVertices = 3 * 100000,
                              kBoundsDraws = 8192, kMaxDrops = 2;
    static constexpr double kNearUnits = 10.0;
    static constexpr uint64_t kCacheBytes = 192ull << 20;
    struct Bounds
    {
        double lo[3] = {}, hi[3] = {}; // world
    };
    struct Track // a draw's bounds as read back
    {
        Bounds bounds;
        uint32_t stable = 0;     // read-backs in a row with the same bounds
        uint64_t frame = 0;      // m_frames of the latest
        uint8_t dropped = 0;     // times kept and then dropped: after kMaxDrops, not kept again
        bool near = false;       // all within kNearUnits of the eye (the player's hands, weapon)
    };
    struct CachedDraw
    {
        uint32_t chunk = 0, first_vertex = 0, vertex_count = 0; // in the chunk's vertices
        uint64_t last_seen = 0;                                // m_frames
        uint32_t missing = 0;                                  // frames in view but not drawn
        Bounds bounds;
    };
    struct Chunk
    {
        std::unique_ptr<Rhi::Buffer> vertices;
        std::unique_ptr<Rhi::AccelerationStructure> blas;
        double eye[3] = {};          // its vertices are relative to this
        std::vector<uint64_t> draws; // identities, in its vertex order
        uint32_t bytes = 0;
        uint64_t last_seen = 0;
        bool dirty = false;
    };
    struct BoundsRead
    {
        uint64_t ticket = 0;
        double eye[3] = {};
        std::vector<uint64_t> draws; // identities, in the read's order
    };
    void UpdateStaticCache(const CapturedScene& scene, std::vector<Rhi::RayInstance>& instances);
    void RequestBounds(const CapturedScene& scene, const std::vector<const CapturedDraw*>& draws);
    // Kept alpha-tested casters (foliage: Sneak King's canopy): a still alpha-tested draw near
    // the eye is kept with its vertices, its own BLAS and its texture's alpha (an R8 copy made
    // while the texture is in use), so it still blocks rays where its leaves are once it leaves
    // the screen. Each frame its vertices are copied after the frame's own in the capture
    // buffer, and the hit table gets a draw for it (its alpha copy), so the alpha-tested ray
    // queries test it as they test the frame's draws. Bounded by count, bytes and distance.
    static constexpr uint32_t kKeptCasters = 64, kKeptPerFrame = 4, kKeptAlphaSize = 256;
    static constexpr uint64_t kKeptBytes = 24ull << 20;
    static constexpr double kKeptRange = 200.0; // world units from the eye to its bounds
    struct KeptCaster
    {
        std::unique_ptr<Rhi::Buffer> vertices;
        std::unique_ptr<Rhi::AccelerationStructure> blas;
        std::unique_ptr<Rhi::Texture> alpha;
        uint32_t alpha_index = 0, sampler = 0, vertex_count = 0, bytes = 0;
        double eye[3] = {};
        Bounds bounds;
        uint64_t last_seen = 0;
    };
    struct KeptHit
    {
        uint32_t first_triangle = 0, texture = 0, sampler = 0;
    };
    void UpdateKeptCasters(const CapturedScene& scene, std::vector<Rhi::RayInstance>& instances);
    bool KeepCaster(const CapturedScene& scene, const CapturedDraw& d, const Bounds& bounds);
    std::unordered_map<uint64_t, KeptCaster> m_kept;
    std::vector<KeptHit> m_kept_hits; // this frame's, for BuildHitTable
    uint64_t m_kept_bytes = 0, m_kept_made = 0, m_kept_dropped = 0;
    std::unique_ptr<Rhi::ComputePipeline> m_alpha_copy;
    bool m_alpha_copy_failed = false;
    bool m_keep_casters = false;
    void MakeChunk(const CapturedScene& scene, const std::vector<const CapturedDraw*>& draws);
    void FreeChunk(uint32_t index);
    void ClearStaticCache();
    void DropCached(std::unordered_map<uint64_t, CachedDraw>::iterator it);
    static bool SameBounds(const Bounds& a, const Bounds& b);
    std::unordered_map<uint64_t, CachedDraw> m_cached;
    std::unordered_map<uint64_t, Track> m_tracks;
    std::vector<std::unique_ptr<Chunk>> m_chunks; // nullptr: freed (indices stay)
    std::vector<BoundsRead> m_bounds_reads;
    uint64_t m_cache_bytes = 0, m_cache_moved = 0, m_cache_missing = 0, m_cache_shared = 0, m_cache_near = 0, m_last_scene_frame = 0;
    double m_last_eye[3] = {};
    // Opacity micromaps (DXR 1.2, RenderCaps::omm_on; docs/phase5-rt.md "DXR 1.2"): each
    // alpha-tested triangle's opacity, baked every frame from its texture (BakeOpacity), linked
    // to the alpha-tested structure; a count of the states read back now and then.
    void BakeOpacity(const CapturedScene& scene, std::vector<Rhi::RayGeometry>& alpha);
    std::unique_ptr<Rhi::ComputePipeline> m_opacity_pipeline, m_opacity_count_pipeline;
    std::unique_ptr<Rhi::Buffer> m_opacity, m_opacity_records;
    std::unique_ptr<Rhi::Texture> m_opacity_counts;
    uint64_t m_opacity_read = 0, m_opacity_frames = 0;
    uint32_t m_opacity_triangles = 0;
    bool m_opacity_failed = false;
    std::unique_ptr<Rhi::ComputePipeline> m_bounds_pipeline;
    std::unique_ptr<Rhi::Buffer> m_bounds_ranges;
    std::unique_ptr<Rhi::Texture> m_bounds_output;
    bool m_bounds_failed = false;
    bool m_static_cache = true;

    // Whether a pass reads the hit table: not at all, if there is one (its shader checks
    // g_TableInfo.x), or only with one (nothing is traced without it).
    enum class HitTable : uint8_t { None, IfAny, Needed };
    Rhi::Texture* RunTrace(TracePass& pass, const char* name, const char* shader, const TraceQuery& query,
                           const float (&params)[4], Rhi::Format format = Rhi::Format::R8G8B8A8_UNORM,
                           HitTable hit_table = HitTable::None);
};
