// Element mask buffers (see element_masks.h).

#include "element_masks.h"

#include "log.h"

#include <algorithm>
#include <cstring>
#include <string>

namespace
{
    // u0: masks, u1: HUD-less colour, u2: UI colour and alpha, u3 (DEBUG_VIEW): the debug view.
    constexpr char kMaskShader[] = R"HLSL(
cbuffer Constants : register(b0)
{
    uint4 g_Info;       // x: front, y: snapshot, z: object motion copy (~0: none), w: rectangles
    uint4 g_Size;       // xy: frame size, zw: render size (the object motion copy's)
    int4 g_Rects[8];    // the rectangles copied before their HUD: left, top, right, bottom
};
Texture2D<float4> g_Textures[] : register(t0, space10);
RWTexture2D<float4> g_Masks : register(u0);
RWTexture2D<float4> g_HudLess : register(u1);
RWTexture2D<float4> g_Ui : register(u2);
#ifdef DEBUG_VIEW
RWTexture2D<float4> g_View : register(u3);
#endif
[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= g_Size.xy))
        return;
    const int2 p = int2(id.xy);
    const float4 front = g_Textures[g_Info.x].Load(int3(p, 0));
    // The last rectangle holding the pixel: tiles overlap by a few pixels, and the later tile
    // drew over the earlier one's overlap.
    int inside = -1;
    for (uint i = 0; i < g_Info.w; i++)
        if (all(p >= g_Rects[i].xy) && all(p < g_Rects[i].zw))
            inside = int(i);
    const float4 before = inside >= 0 ? g_Textures[g_Info.y].Load(int3(p, 0)) : front;
    // Half a step of 8 bits: what the HUD did not change reads the same.
    const float hud = any(abs(front.rgb - before.rgb) > 0.5 / 255.0) ? 1.0 : 0.0;
    float arms = 0.0;
    if (g_Info.z != 0xFFFFFFFF)
    {
        const int2 q = min(int2((float2(p) + 0.5) * float2(g_Size.zw) / float2(g_Size.xy)), int2(g_Size.zw) - 1);
        arms = g_Textures[g_Info.z].Load(int3(q, 0)).w > 0.5 ? 1.0 : 0.0;
    }
    g_Masks[p] = float4(hud, arms, max(hud, arms), 1.0);
    g_HudLess[p] = float4(before.rgb, 1.0);
    // The presented colour everywhere (so that filtering it at another size keeps the HUD's
    // colour at its edges), alpha 1 on the HUD: frame generation's UI colour and alpha.
    g_Ui[p] = float4(front.rgb, hud);
#ifdef DEBUG_VIEW
    const float3 dim = front.rgb * 0.35;
    g_View[p] = float4(lerp(lerp(dim, float3(0.1, 1.0, 0.2), arms * 0.7), float3(1.0, 0.15, 0.1), hud * 0.8), 1.0);
#endif
}
)HLSL";

    bool Overlaps(const Rhi::Rect& a, const Rhi::Rect& b)
    {
        return a.left < b.right && b.left < a.right && a.top < b.bottom && b.top < a.bottom;
    }
}

bool ElementMasks::Ensure(const Rhi::Texture& like)
{
    const uint32_t w = like.Width(), h = like.Height();
    if (m_snapshot != nullptr && m_snapshot->Width() == w && m_snapshot->Height() == h && m_snapshot->GetFormat() == like.GetFormat())
        return true;
    Rhi::TextureDesc td;
    td.width = w;
    td.height = h;
    td.format = like.GetFormat();
    td.name = "Element masks: HUD-less snapshot";
    m_snapshot = m_device->CreateTexture(td);
    td.unordered_access = true;
    td.name = "Element masks: HUD-less colour";
    m_hudless = m_device->CreateTexture(td);
    td.format = Rhi::Format::R8G8B8A8_UNORM;
    td.name = "Element masks: HUD / arms";
    m_masks = m_device->CreateTexture(td);
    td.format = Rhi::Format::R16G16B16A16_FLOAT;
    td.name = "Element masks: UI colour and alpha";
    m_ui = m_device->CreateTexture(td);
    td.format = like.GetFormat();
    td.name = "Element masks: debug view";
    m_view = m_device->CreateTexture(td);
    if (m_snapshot == nullptr || m_hudless == nullptr || m_masks == nullptr || m_ui == nullptr || m_view == nullptr)
    {
        LOG_GPU(ERROR, "Element masks: the %ux%u textures could not be created; masks off", w, h);
        m_failed = true;
        return false;
    }
    LOG_GPU(INFO, "Element masks: %ux%u HUD-less colour and HUD / arms masks", w, h);
    return true;
}

void ElementMasks::NoteDraw(Rhi::Texture& target, const Rhi::Rect& scissor, bool reads_resolved, bool samples)
{
    if (m_failed || scissor.right <= scissor.left || scissor.bottom <= scissor.top)
        return;
    if (reads_resolved)
    {
        // Post-processing over a tile after its HUD began would be left out of the HUD-less
        // colour. (The next tile's bloom passes draw small rectangles at the target's corner,
        // over a tile already resolved: not that.)
        const bool same_tile = std::any_of(m_rects.begin(), m_rects.end(), [&](const Rhi::Rect& r) {
            return Overlaps(r, scissor) && scissor.left <= r.left && scissor.right >= r.right;
        });
        if (same_tile && m_late_post++ < 3)
            LOG_GPU(WARN, "Element masks: a post-processing draw (scissor (%d,%d)-(%d,%d)) after the HUD began there; "
                          "the HUD-less colour misses it",
                    scissor.left, scissor.top, scissor.right, scissor.bottom);
        return;
    }
    if (!samples)
        return; // a clear or a flat rectangle (element_masks.h)
    // A HUD draw: the first in its rectangle copies the picture as it is.
    for (const Rhi::Rect& r : m_rects)
        if (scissor.left >= r.left && scissor.top >= r.top && scissor.right <= r.right && scissor.bottom <= r.bottom)
            return;
    if (m_rects.size() >= kMaxRects || !Ensure(target))
        return;
    Rhi::Rect r = scissor;
    r.right = std::min<int32_t>(r.right, int32_t(target.Width()));
    r.bottom = std::min<int32_t>(r.bottom, int32_t(target.Height()));
    if (r.right <= r.left || r.bottom <= r.top)
        return;
    Rhi::ScopedMarker marker(*m_device, "Element masks: HUD-less copy");
    m_device->CopyTexture(*m_snapshot, uint32_t(r.left), uint32_t(r.top), target, uint32_t(r.left), uint32_t(r.top), uint32_t(r.right - r.left),
                          uint32_t(r.bottom - r.top));
    m_rects.push_back(r);
}

Rhi::Texture* ElementMasks::EndFrame(uint64_t frame, Rhi::Texture& front, Rhi::Texture* object_motion, uint32_t render_width,
                                     uint32_t render_height)
{
    std::vector<Rhi::Rect> rects;
    rects.swap(m_rects);
    m_built = false;
    if (m_failed || (rects.empty() && object_motion == nullptr && !m_debug) || !Ensure(front))
        return nullptr;
    auto& pipeline = m_debug ? m_debug_pipeline : m_pipeline;
    if (pipeline == nullptr)
    {
        std::string error;
        const std::string source = std::string(m_debug ? "#define DEBUG_VIEW 1\n" : "") + kMaskShader;
        pipeline = m_device->CreateComputePipeline(source, m_debug ? "Element masks (debug view)" : "Element masks", error);
        if (pipeline == nullptr)
        {
            LOG_GPU(ERROR, "Element masks: the shader did not build; masks off:\n%s", error.c_str());
            m_failed = true;
            return nullptr;
        }
    }
    struct
    {
        uint32_t info[4];
        uint32_t size[4];
        int32_t rects[8][4];
    } c{};
    c.info[0] = m_device->TextureIndex(front, Rhi::Swizzle{});
    c.info[1] = m_device->TextureIndex(*m_snapshot, Rhi::Swizzle{});
    c.info[2] = object_motion != nullptr ? m_device->TextureIndex(*object_motion, Rhi::Swizzle{}) : 0xFFFFFFFFu;
    c.info[3] = uint32_t(rects.size());
    c.size[0] = front.Width(), c.size[1] = front.Height();
    c.size[2] = std::max(render_width, 1u), c.size[3] = std::max(render_height, 1u);
    for (size_t i = 0; i < rects.size(); i++)
        c.rects[i][0] = rects[i].left, c.rects[i][1] = rects[i].top, c.rects[i][2] = rects[i].right, c.rects[i][3] = rects[i].bottom;
    Rhi::ScopedMarker marker(*m_device, "Element masks");
    Rhi::ComputeBindings bind;
    bind.constants = &c;
    bind.constants_size = sizeof(c);
    bind.output = m_masks.get();
    bind.more_outputs[0] = m_hudless.get();
    bind.more_outputs[1] = m_ui.get();
    if (m_debug)
        bind.more_outputs[2] = m_view.get();
    m_device->Dispatch(*pipeline, bind, (front.Width() + 7) / 8, (front.Height() + 7) / 8, 1);
    m_built = true;
    if (m_frames++ % 1800 == 0)
        LOG_GPU(INFO, "Element masks: frame %llu, %zu HUD rectangle(s) copied, arms flags %s", static_cast<unsigned long long>(frame),
                rects.size(), object_motion != nullptr ? "read" : "none (no per-object motion this frame)");
    m_device->TagHudLessColour(*m_hudless, frame);
    return m_debug ? m_view.get() : nullptr;
}
