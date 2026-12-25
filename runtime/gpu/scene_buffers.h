#pragma once
// Scene buffers export (CLAUDE.md §5.4 "Denoising & Reconstruction", Phase 4 "motion
// vectors"): per frame, from the title's scene depth and its main camera, the renderer makes
//   linear depth   R32_FLOAT           view-space depth (clip w) in world units; FLT_MAX where
//                                      nothing was drawn (depth 1, the sky / cleared depth)
//   normals        R16G16B16A16_FLOAT  world-space unit normal (xyz) facing the camera,
//                                      reconstructed from depth; w = 1, or all 0 where nothing
//                                      was drawn
//   motion vectors R16G16_FLOAT        pixels from where a point is this frame to where it was
//                                      in the previous frame (previous - current, +y down), as
//                                      DLSS / FSR / XeSS take them; the objects' own motion
//                                      where the scene draws gave it, else the camera's (below)
// for the upscalers and denoisers that come later (Phase 4 SDKs, Phase 5).
//
// Inputs. The scene depth: the logical depth target, copied at each full-size depth resolve of
// the frame (the title resolves its scene depth for its post-processing; with predicated tiling
// that is one resolve per tile), so the copy holds the depth of the 3D scene without the HUD
// and post-processing that follow. The camera: Video::GetSceneCamera for the frame (its
// world-to-clip matrix, set by patches/scene_camera.cpp; menus and loading screens have none,
// and then nothing is exported). The previous frame's camera gives the motion vectors.
//
// Motion vectors are those of the camera (every pixel reprojected as if it were static
// geometry), except where the scene draws wrote the per-object motion target
// (object_motion_shader.h; CommandProcessor, unless --no-object-motion): there each pixel moves with
// its object, from that draw's previous-frame constants (docs/phase4-modern.md).
//
// Camera jitter (CommandProcessor, for temporal upscalers): the scene is drawn shifted by the
// frame's jitter, so the depth at pixel p is that of the point at p + 0.5 - jitter of the
// unjittered picture. The export reconstructs positions there, so linear depth, normals and
// motion vectors are all of unjittered positions: the motion vectors carry no jitter, as
// DLSS / FSR / XeSS expect, and the upscaler takes the jitter separately.
//
// Debug views (runner flag --scene-view, CLAUDE.md §8): present one buffer instead of the frame.

#include "kernel_video.h"
#include "rhi.h"

#include <cstdint>
#include <memory>

class SceneBuffers
{
public:
    enum class DebugView : uint8_t
    {
        Off,
        Depth,        // linear depth, log scale: white at the near plane, black at 4096 units / sky
        Normals,      // world normal * 0.5 + 0.5
        Motion,       // 0.5 + motion / 32 pixels in red (x) and green (y); grey = still
        Reprojection, // |frame - previous frame fetched at the motion vector| x 4: near black
                      // where the vectors are right (static scenery under camera motion); both
                      // frames' jitter is taken into account
        Objects,      // where the scene draws gave their own motion: green, plus red by its
                      // distance from the camera's (2 pixels = full red); near black where the
                      // camera's motion is used
    };
    // Parses a --scene-view value: off, depth, normals, motion, reprojection, objects.
    static bool ParseDebugView(const char* text, DebugView& out);
    // Clip space to world space relative to the eye (inverse of the camera's world_to_clip,
    // in double, then T(-eye); row-major, column vectors). False if the matrix is singular.
    static bool ClipToEyeRelativeWorld(const Video::SceneCamera& camera, float (&out)[16]);

    explicit SceneBuffers(Rhi::Device* device) : m_device(device) {}
    void SetDebugView(DebugView view) { m_debug_view = view; }

    // A full-size depth resolve: copy the rectangle of the logical depth target. width x height:
    // the scene's render size (the buffers' size), the top-left of the target when the scene is
    // drawn below the logical size (upscaler modes).
    // object_motion: the logical-size per-object motion target (R16G16B16A16_FLOAT), copied
    // over the same rectangle; nullptr without per-object motion.
    // depth_scale, depth_offset: the scene draws' viewport z (depth = scale * clip z + offset):
    // the copy holds clip z, 0 near .. 1 far, for a title with inverted depth too (Big Bumpin':
    // scale -1, offset 1, depth function greater-equal, cleared to 0).
    void CaptureDepth(Rhi::Texture& depth, const Rhi::Rect& rect, uint32_t width, uint32_t height,
                      Rhi::Texture* object_motion = nullptr, float depth_scale = 1.0f, float depth_offset = 0.0f);
    // The same copy into a texture of its own, for ray-traced shadows while the scene is still
    // being drawn (it does not count as the frame's scene depth). Null on failure (logged).
    Rhi::Texture* CopyDepthForShadows(Rhi::Texture& depth, const Rhi::Rect& rect, uint32_t width, uint32_t height,
                                      float depth_scale = 1.0f, float depth_offset = 0.0f);

    // Export the buffers when the frame has scene depth and a camera: once the scene is drawn
    // (for an upscaler, before post-processing), else at the swap. Once per frame; true if
    // exported. jitter: the scene's jitter this frame (x, y pixels), nullptr if unjittered.
    bool Export(uint64_t frame, const float* jitter);
    // At the frame's swap (GPU thread): Export if not done yet, then the debug view.
    // Returns the texture to present instead of `front` (a debug view), or nullptr.
    Rhi::Texture* EndFrame(uint64_t frame, Rhi::Texture* front, const float* jitter);

    // The last exported buffers (nullptr before the first); Exported() is the frame they are of.
    Rhi::Texture* LinearDepth() const { return m_linear.get(); }
    Rhi::Texture* Normals() const { return m_normals.get(); }
    Rhi::Texture* MotionVectors() const { return m_motion.get(); }
    // The copy of the per-object motion target made this frame (render size; w: the arms flag,
    // object_motion_shader.h), or nullptr. Valid until EndFrame.
    Rhi::Texture* ObjectMotionThisFrame() const
    {
        return m_object_captured || (m_exported_now && m_has_object_motion) ? m_object_motion.get() : nullptr;
    }
    uint64_t Exported() const { return m_exported_frame; }
    // Of the last export: the scene's device depth (R32_FLOAT copy), whether the previous
    // frame was exported too (motion vectors have history), the camera's near plane and
    // vertical field of view (radians).
    Rhi::Texture* DeviceDepth() const { return m_depth.get(); }
    bool HasHistory() const { return m_has_history; }
    float NearPlane() const { return m_near_plane; }
    float FovY() const { return m_fov_y; }
    // Of the last export: its camera's matrices and axes, without jitter.
    const Rhi::UpscaleCamera& Camera() const { return m_camera; }

private:
    enum Pass : uint8_t { kCopyDepth, kLinearDepth, kNormals, kMotion, kDebug, kPassCount };
    Rhi::Pipeline* GetPipeline(Pass pass);
    bool EnsureTextures(uint32_t width, uint32_t height);
    static constexpr uint32_t kIndexCount = 12; // the SharedConstants of kPixel
    void RunPass(Pass pass, Rhi::Texture& target, const void* constants, uint32_t constants_size, const uint32_t (&indices)[kIndexCount],
                 const Rhi::Rect* scissor = nullptr);

    Rhi::Device* m_device;
    DebugView m_debug_view = DebugView::Off;
    std::unique_ptr<Rhi::Pipeline> m_pipelines[kPassCount];
    bool m_pipeline_failed[kPassCount] = {};
    std::unique_ptr<Rhi::Texture> m_depth, m_linear, m_normals, m_motion, m_debug, m_previous_front;
    std::unique_ptr<Rhi::Texture> m_shadow_depth; // CopyDepthForShadows
    std::unique_ptr<Rhi::Texture> m_object_motion; // copy of the per-object motion target
    bool m_depth_captured = false; // this frame
    bool m_object_captured = false; // this frame
    bool m_has_object_motion = false; // the last export
    bool m_previous_front_valid = false;
    uint64_t m_exported_frame = 0;
    uint32_t m_sizes_logged = 0;
    Video::SceneCamera m_previous_camera;
    uint64_t m_previous_camera_frame = 0;
    float m_previous_jitter[2] = {};
    alignas(16) float m_constants[44] = {}; // the last export's pass constants
    bool m_export_tried = false;            // this frame
    bool m_exported_now = false;            // this frame
    bool m_has_history = false;
    float m_near_plane = 1.0f, m_fov_y = 1.0f;
    Rhi::UpscaleCamera m_camera;
    uint32_t m_exports = 0;
};
