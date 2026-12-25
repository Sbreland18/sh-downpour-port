#pragma once
// Element mask buffers (CLAUDE.md §5.4 "exclusion/element mask buffers", §8; graphics.ini
// MaskBuffers, PC Settings > Advanced). Per frame, at the display size:
//   HUD-less colour  R8G8B8A8  the frame with post-processing but before the HUD is drawn
//                              (Streamline's kBufferTypeHUDLessColor, tagged at the swap)
//   masks            R8G8B8A8  r: HUD (1 where the HUD changed the picture), g: first-person
//                              arms and weapon, b: either, a: 1
//   UI colour+alpha  RGBA16F   the presented frame's colour, alpha the HUD mask (DLSS Frame
//                              Generation's kBufferTypeUIColorAndAlpha, d3d12_device.cpp)
// for frame generation and the DLSS 5 slot (dlss5_slot.h), and the debug view
// `--scene-view masks` (the frame dimmed, the HUD red, the arms green).
//
// Where the HUD starts (checked by tracing level 1, docs/phase5-notes.md "Element masks"):
// after the scene colour is resolved, the title's post-processing passes all read textures it
// resolved (the scene, its bloom chain, the composite); the HUD's draws (XUI's text and
// images, the health bar) read only ordinary textures. So, after the scene's resolve, the
// first draw into a tile's rectangle that reads no resolved texture starts that tile's HUD:
// the rectangle is copied then (the HUD-less colour). With predicated tiling each tile does
// this in turn. A tile without HUD draws keeps the final picture as its HUD-less colour.
// A draw that samples no texture is neither: it may clear the target before a pass that reads the scene.
//
// The arms: the scene draws made with another camera than the scene's (patches/
// scene_camera.cpp: near plane 0.01 against 4.3) are flagged in the per-object motion
// target's w (object_motion_shader.h); the flag is read from the scene buffers' copy of it.
//
// Debug markers: "Element masks: HUD-less copy", "Element masks".

#include "rhi.h"

#include <cstdint>
#include <memory>
#include <vector>

class ElementMasks
{
public:
    explicit ElementMasks(Rhi::Device* device) : m_device(device) {}
    void SetDebugView(bool on) { m_debug = on; }

    // A draw after the scene colour was resolved, into the logical target `target` within
    // `scissor`. reads_resolved: it samples a texture the title resolved (post-processing).
    // samples: it samples any texture; one that samples none (a clear rectangle) starts no HUD.
    void NoteDraw(Rhi::Texture& target, const Rhi::Rect& scissor, bool reads_resolved, bool samples);

    // At the swap: builds the masks from `front` (the frame as presented, the logical size)
    // and the arms flags (`object_motion`: the scene buffers' copy, render size, or nullptr).
    // Returns the debug view to present (with it on), else nullptr. Resets for the next frame.
    Rhi::Texture* EndFrame(uint64_t frame, Rhi::Texture& front, Rhi::Texture* object_motion, uint32_t render_width, uint32_t render_height);

    // Of the last frame built (nullptr before the first).
    Rhi::Texture* HudLessColour() const { return m_built ? m_hudless.get() : nullptr; }
    Rhi::Texture* Masks() const { return m_built ? m_masks.get() : nullptr; }
    Rhi::Texture* UiColourAlpha() const { return m_built ? m_ui.get() : nullptr; }

private:
    bool Ensure(const Rhi::Texture& like);

    Rhi::Device* m_device;
    bool m_debug = false;
    bool m_failed = false;
    bool m_built = false;
    std::unique_ptr<Rhi::ComputePipeline> m_pipeline, m_debug_pipeline;
    std::unique_ptr<Rhi::Texture> m_snapshot; // the tiles' rectangles copied before their HUD
    std::unique_ptr<Rhi::Texture> m_hudless, m_masks, m_ui, m_view;
    std::vector<Rhi::Rect> m_rects; // this frame's copied rectangles (at most kMaxRects)
    static constexpr size_t kMaxRects = 8;
    uint32_t m_late_post = 0;       // post-processing draws after a tile's HUD began (logged)
    uint64_t m_frames = 0;
};
