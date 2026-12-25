#pragma once
// Scene geometry for ray tracing (Phase 5, docs/phase5-rt.md "Scene geometry"). The renderer
// hands each frame's opaque 3D-scene triangles, in world space, to an observer (runtime/rt/),
// which builds its acceleration structures from them. The raster path does not depend on the
// observer: without one nothing is captured and nothing changes.
//
// How (command_processor_draw.cpp, CaptureDraw): after a scene draw that writes depth without
// blending (triangle lists and strips from the guest's vertex and index buffers), the same
// geometry is drawn once more with the capture variant of its vertex shader
// (ObjectMotionShader::MakeCaptureVariant) and stream output. The variant turns the guest's clip
// position into the world position relative to the eye with the inverse of the frame's scene
// camera (Video::GetSceneCamera), so every scene draw made with that camera lands in one world
// space. Stream output writes each triangle's three vertices (float4 position, w = 1, then
// TEXCOORD0 as the vertex shader wrote it: Rhi::kCapturedVertexBytes) one after another, strips
// included, into the frame's capture buffer. There are two, a frame each in turn, so the last
// frame's vertices can be read while this frame's are captured. A draw seen before in the frame
// (the same shader, vertex and index buffers, count and vertex constants: the scene is drawn in
// three tiles, and objects again for other passes) is not captured again.

#include "kernel_video.h"
#include "rhi.h"

#include <cstdint>
#include <vector>

struct CapturedDraw
{
    uint32_t first_vertex = 0, vertex_count = 0; // in CapturedScene::positions (Rhi::kCapturedVertexBytes each)
    uint64_t vs = 0, ps = 0;                     // microcode hashes
    // Its identity across frames: the vertex shader, vertex and index buffers, first vertex,
    // count and primitive, not the vertex constants (they hold the camera). Instances of one
    // mesh share it; one frame can hold several draws with the same identity.
    uint64_t identity = 0;
    // For the static geometry cache: the identity with, for a mesh drawn more than once a
    // frame, the draw's place among them (its nth draw this frame), so that each placement of a
    // shared mesh is tracked on its own (its bounds then tell whether it stayed put).
    uint64_t cache_key = 0;
    bool alpha_test = false;
    // The texture its colour comes from (material_shader.h), if that is a 2D texture: bindless
    // texture and sampler indices (Rhi::Device::TextureIndex, SamplerIndex).
    bool has_texture = false;
    uint32_t texture = 0, sampler = 0;
    uint32_t shadow_group = 0; // the title draws it into a shadow map: the map's number, 1 to 4095
    // alpha_test: the texture with the holes (0: texture), its channel (3: alpha), and the value
    // from which it is solid.
    uint32_t mask_texture = 0;
    uint8_t mask_channel = 3;
    float mask_reference = 0.5f;
    float tint[3] = {1.0f, 1.0f, 1.0f}; // the material's colour is its texture times this
    // Its texture's material (material_overrides.h; defaults without an override).
    float roughness = 1.0f, metallic = 0.0f;
    float emissive[3] = {};
};

struct CapturedScene
{
    uint64_t frame = 0;              // its VdSwap number
    Rhi::Buffer* positions = nullptr; // per vertex: float4 (xyz: world position minus the eye, w = 1), float4 TEXCOORD0
    uint32_t vertex_count = 0;
    std::vector<CapturedDraw> draws;
    Video::SceneCamera camera;
    float clip_to_world[16] = {};    // clip to eye-relative world, row-major, column vectors
    uint32_t width = 0, height = 0;  // the logical render target (the frame's size)
    Rhi::Texture* frame_texture = nullptr; // the frame as resolved (may be null)
    std::vector<Video::SceneLight> lights; // the frame's lights (Video::GetSceneLights)
};

// Ray-traced shadows (docs/phase5-rt.md "Milestone 3"). The game shadows each light with
// stencil shadow volumes: a quad sets the light's screen rectangle to a reference value, the
// volumes change it where a pixel is in shadow, and the light's draws test for the reference
// value. With ray-traced shadows the renderer skips the volumes and asks the observer which
// pixels of the rectangle the light does not reach; it then writes a different stencil value
// there itself.
struct TraceQuery
{
    Video::SceneLight light;
    Rhi::Texture* depth = nullptr;  // R32_FLOAT copy of the scene's device depth so far
    Rhi::Rect rect;                 // the pixels to trace, in depth's pixels
    Video::SceneCamera camera;      // this frame's
    float clip_to_world[16] = {};   // this frame's clip to eye-relative world
    // TraceIndirect: the frame is upscaled by DLSS Ray Reconstruction, which denoises the
    // light itself and needs its guides (SceneObserver::RayReconstructionGuides) for the rectangle.
    bool guides = false;
    // TraceIndirect: the frame is upscaled by FSR and RtRayRegeneration is on, so AMD FSR Ray
    // Regeneration may denoise the light (where the GPU has it; NRD otherwise). jitter: the
    // frame's, in depth's pixels (+x right, +y down).
    bool ray_regeneration = false;
    float jitter[2] = {};
    // TraceShadows: soft shadows wanted (the mask's red is then the fraction of the light
    // blocked; hard shadows, 0 or 1, if they cannot be made).
    bool soft = false;
    // TraceShadows, soft: the light's radius in world units (0: graphics.ini RtSoftShadows').
    float light_radius = 0.0f;
};

// DLSS Ray Reconstruction's guides for the frame (Rhi::UpscaleParams), at the depth's size.
struct RayReconstructionGuides
{
    Rhi::Texture* diffuse_albedo = nullptr;
    Rhi::Texture* specular_albedo = nullptr;
    Rhi::Texture* normal_roughness = nullptr;
    Rhi::Texture* specular_hit_distance = nullptr; // optional (path tracing): R16F, world units
};

// Ray-traced reflections: what the scene's pixel shaders that sample a cube map need to trace
// their reflection rays for the rest of the frame (xenos_shader_common.h).
struct ReflectionQuery
{
    Video::SceneCamera camera;     // this frame's
    float clip_to_world[16] = {};  // this frame's clip to eye-relative world
    float width = 0, height = 0;   // the scene's pixels (render size)
};

class SceneObserver
{
public:
    virtual ~SceneObserver() = default;
    // GPU thread, while the frame is drawn: a texture the size of query.depth whose red channel
    // is 1 where the light is blocked, in query.rect (with query.soft, the fraction of the
    // light blocked); nullptr if it cannot tell (the renderer then draws the game's shadow
    // volumes).
    virtual Rhi::Texture* TraceShadows(const TraceQuery& query) { (void)query; return nullptr; }
    // Ray-traced ambient light, for the game's base pass (query.light is not used): a texture
    // like TraceShadows' to apply to the colour target as colour * alpha + rgb. nullptr if it
    // cannot tell.
    //   TraceAmbientOcclusion  alpha: how open each pixel's hemisphere is (1: nothing near,
    //                          0: closed); rgb 0
    //   TraceIndirect          rgb: the light the engine's lights bounce onto each pixel off
    //                          the surfaces around it (one bounce, the pixel's own texture
    //                          applied); alpha: as TraceAmbientOcclusion's if occlusion, else 1
    virtual Rhi::Texture* TraceAmbientOcclusion(const TraceQuery& query) { (void)query; return nullptr; }
    virtual Rhi::Texture* TraceIndirect(const TraceQuery& query, bool occlusion)
    {
        (void)query, (void)occlusion;
        return nullptr;
    }
    // Ray-traced reflections: before a frame's first draw that samples a cube map, and the first
    // after its geometry is built. Fills
    // bindings (Rhi::RasterRayBindings; what they point to stays valid until the next build)
    // and returns true, or false if there is nothing to trace (the cube maps are sampled).
    virtual bool ReflectionBindings(const ReflectionQuery& query, Rhi::RasterRayBindings& bindings)
    {
        (void)query, (void)bindings;
        return false;
    }
    // The guides TraceIndirect wrote for queries with guides set; false if there are none of
    // the given size.
    virtual bool GetRayReconstructionGuides(uint32_t width, uint32_t height, RayReconstructionGuides& out)
    {
        (void)width, (void)height, (void)out;
        return false;
    }
    // GPU thread, at every frame's swap, before OnSceneCaptured (if that comes then), while the frame's
    // commands are still being recorded: finishes what its traces began (the neural radiance cache trains).
    virtual void OnFrameEnd() {}
    // GPU thread, at the frame's swap, while its commands are still being recorded. Returns a
    // texture to present instead of the frame (a debug view), or nullptr.
    virtual Rhi::Texture* OnSceneCaptured(const CapturedScene& scene) = 0;
};
