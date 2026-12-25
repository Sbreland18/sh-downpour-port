// Scene buffers export: linear depth, normals and motion vectors (see scene_buffers.h).
#include "scene_buffers.h"

#include "log.h"

#include <cmath>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace
{
    // Full-screen triangle.
    constexpr char kVertex[] = R"HLSL(
float4 main(uint id : SV_VertexID) : SV_Position
{
    float2 uv = float2((id << 1) & 2, id & 2);
    return float4(uv * float2(2, -2) + float2(-1, 1), 0, 1);
}
)HLSL";

    // One source for every pass, selected by PASS. Matrices are row_major and multiply column
    // vectors, as the title's (Video::SceneCamera).
    constexpr char kPixel[] = R"HLSL(
cbuffer PassConstants : register(b1, space4)
{
    row_major float4x4 g_ClipToRelWorld; // clip -> world position relative to the eye (homogeneous)
    row_major float4x4 g_ClipToPrevClip; // clip -> the previous frame's clip
    float4 g_Size;                       // width, height, 1 / width, 1 / height
    float4 g_Params;                     // x: debug view, y: near plane; depth copy: z, w the title's depth = z * clip z + w
    float4 g_Jitter;                     // xy: this frame's camera jitter (pixels), zw: the previous frame's
};
cbuffer SharedConstants : register(b2, space4)
{
    uint g_Depth, g_Linear, g_Normals, g_Motion, g_Front, g_PreviousFront, g_HasPrevious, g_Sampler;
    uint g_ObjectMotion, g_HasObjectMotion, g_Unused0, g_Unused1;
};
Texture2D<float4> g_Textures[] : register(t0, space0);
SamplerState g_Samplers[] : register(s0, space3);

#define FLT_MAX asfloat(0x7f7fffff)

float Depth(int2 p)
{
    return g_Textures[g_Depth].Load(int3(clamp(p, int2(0, 0), int2(g_Size.xy) - 1), 0)).r;
}
float4 Clip(int2 p, float d)
{
    // The jittered picture shows at pixel p what is at p + 0.5 - jitter without jitter.
    float2 ndc = (float2(p) + 0.5 - g_Jitter.xy) * g_Size.zw * float2(2, -2) + float2(-1, 1);
    return float4(ndc, d, 1);
}
// Position relative to the eye; valid: something was drawn there (depth < 1, in front).
float3 RelPos(int2 p, out bool valid)
{
    float d = Depth(p);
    float4 h = mul(g_ClipToRelWorld, Clip(p, d));
    valid = d < 1 && h.w > 0;
    return valid ? h.xyz / h.w : 0;
}

float4 main(float4 pos : SV_Position) : SV_Target
{
    int2 p = int2(pos.xy);
#if PASS == 0 // copy the logical depth target, as clip z / w (0 near .. 1 far: not inverted)
    float d = g_Textures[g_Depth].Load(int3(p, 0)).r;
    return g_Params.z != 0 ? (d - g_Params.w) / g_Params.z : d;
#elif PASS == 1 // linear depth: clip w = 1 / w of the reconstructed homogeneous position
    float d = Depth(p);
    float w = mul(g_ClipToRelWorld, Clip(p, d)).w;
    return d < 1 && w > 0 ? 1 / w : FLT_MAX;
#elif PASS == 2 // world normal from the positions of the pixel and its neighbours
    bool v, vl, vr, vu, vd;
    float3 c = RelPos(p, v);
    float3 l = RelPos(p + int2(-1, 0), vl), r = RelPos(p + int2(1, 0), vr);
    float3 u = RelPos(p + int2(0, -1), vu), dn = RelPos(p + int2(0, 1), vd);
    if (!v || !(vl || vr) || !(vu || vd))
        return 0;
    // The nearer neighbour on each axis, so edges take the surface the pixel is on.
    float3 dx = vl && (!vr || length(c - l) < length(r - c)) ? c - l : r - c;
    float3 dy = vu && (!vd || length(c - u) < length(dn - c)) ? c - u : dn - c;
    float3 n = cross(dx, dy);
    float len = length(n);
    if (len <= 0)
        return 0;
    n /= len;
    return float4(dot(n, c) > 0 ? -n : n, 1);
#elif PASS == 3 // motion vectors: previous - current position, in pixels
    if (g_HasObjectMotion != 0)
    {
        // Written by the scene draw that left this pixel (its own previous constants).
        float4 o = g_Textures[g_ObjectMotion].Load(int3(p, 0));
        if (o.z > 0)
            return float4(o.xy, 0, 0);
    }
    if (g_HasPrevious == 0)
        return 0;
    float4 clip = Clip(p, Depth(p));
    float4 prev = mul(g_ClipToPrevClip, clip);
    if (prev.w <= 0)
        return 0;
    return float4((prev.xy / prev.w - clip.xy) * float2(0.5, -0.5) * g_Size.xy, 0, 0);
#else // debug views
    uint view = uint(g_Params.x);
    float3 rgb = 0;
    if (view == 1)
    {
        float z = g_Textures[g_Linear].Load(int3(p, 0)).r;
        float nearz = max(g_Params.y, 1e-3);
        rgb = z >= FLT_MAX ? 0 : 1 - saturate(log2(max(z, nearz) / nearz) / log2(4096 / nearz));
    }
    else if (view == 2)
    {
        float4 n = g_Textures[g_Normals].Load(int3(p, 0));
        rgb = n.w > 0 ? n.xyz * 0.5 + 0.5 : 0;
    }
    else if (view == 3)
    {
        float2 mv = g_Textures[g_Motion].Load(int3(p, 0)).xy;
        rgb = float3(saturate(0.5 + mv / 32), 0.5);
    }
    else if (view == 5)
    {
        // Green: the object's own motion; red: how far it is from the camera's (2 pixels =
        // full red). Static scenery is green; moving objects (and errors) show red.
        float4 o = g_HasObjectMotion != 0 ? g_Textures[g_ObjectMotion].Load(int3(p, 0)) : 0;
        float4 clip = Clip(p, Depth(p));
        float4 prev = mul(g_ClipToPrevClip, clip);
        float2 camera = g_HasPrevious != 0 && prev.w > 0 ? (prev.xy / prev.w - clip.xy) * float2(0.5, -0.5) * g_Size.xy : 0;
        rgb = o.z > 0 ? float3(saturate(length(o.xy - camera) / 2), 0.6, 0) : 0.05;
    }
    else if (view == 4)
    {
        uint2 size;
        g_Textures[g_Front].GetDimensions(size.x, size.y);
        float3 current = g_Textures[g_Front].Load(int3(min(uint2(p), size - 1), 0)).rgb;
        rgb = current;
        if (g_HasPrevious != 0)
        {
            // Bilinear: a nearest fetch would itself be up to half a pixel off on every edge.
            // Unjittered position + motion = where it was; the previous picture shows that at
            // + its own jitter.
            float2 mv = g_Textures[g_Motion].Load(int3(p, 0)).xy;
            float2 q = (float2(p) + 0.5 - g_Jitter.xy + mv + g_Jitter.zw) / float2(size);
            float3 previous = g_Textures[g_PreviousFront].SampleLevel(g_Samplers[g_Sampler], q, 0).rgb;
            rgb = saturate(abs(current - previous) * 4);
        }
    }
    return float4(rgb, 1);
#endif
}
)HLSL";

    using Matrix = double[16];

    void Load(const float (&in)[16], Matrix out)
    {
        for (int i = 0; i < 16; ++i)
            out[i] = in[i];
    }

    void Multiply(const Matrix a, const Matrix b, Matrix out)
    {
        for (int r = 0; r < 4; ++r)
            for (int c = 0; c < 4; ++c)
            {
                double s = 0;
                for (int k = 0; k < 4; ++k)
                    s += a[r * 4 + k] * b[k * 4 + c];
                out[r * 4 + c] = s;
            }
    }

    // Gauss-Jordan with partial pivoting; false if singular.
    bool Invert(const Matrix m, Matrix out)
    {
        double a[4][8];
        for (int r = 0; r < 4; ++r)
            for (int c = 0; c < 8; ++c)
                a[r][c] = c < 4 ? m[r * 4 + c] : (c - 4 == r ? 1.0 : 0.0);
        for (int c = 0; c < 4; ++c)
        {
            int pivot = c;
            for (int r = c + 1; r < 4; ++r)
                if (std::fabs(a[r][c]) > std::fabs(a[pivot][c]))
                    pivot = r;
            if (std::fabs(a[pivot][c]) < 1e-12)
                return false;
            if (pivot != c)
                for (int k = 0; k < 8; ++k)
                    std::swap(a[c][k], a[pivot][k]);
            const double inv = 1.0 / a[c][c];
            for (int k = 0; k < 8; ++k)
                a[c][k] *= inv;
            for (int r = 0; r < 4; ++r)
                if (r != c && a[r][c] != 0)
                {
                    const double f = a[r][c];
                    for (int k = 0; k < 8; ++k)
                        a[r][k] -= f * a[c][k];
                }
        }
        for (int r = 0; r < 4; ++r)
            for (int c = 0; c < 4; ++c)
                out[r * 4 + c] = a[r][c + 4];
        return true;
    }

    bool ClipToRelWorld(const Video::SceneCamera& camera, Matrix rel)
    {
        Matrix world_to_clip, clip_to_world;
        Load(camera.world_to_clip, world_to_clip);
        if (!Invert(world_to_clip, clip_to_world))
            return false;
        std::memcpy(rel, clip_to_world, sizeof(Matrix));
        for (int r = 0; r < 3; ++r)
            for (int k = 0; k < 4; ++k)
                rel[r * 4 + k] -= double(camera.eye[r]) * clip_to_world[12 + k];
        return true;
    }

    struct PassConstants
    {
        float clip_to_rel_world[16];
        float clip_to_previous_clip[16];
        float size[4];
        float params[4];
        float jitter[4];
    };
    static_assert(sizeof(PassConstants) == 176);

    void Store(const Matrix in, float (&out)[16])
    {
        for (int i = 0; i < 16; ++i)
            out[i] = float(in[i]);
    }

    void SetSize(PassConstants& c, const Rhi::Texture& t)
    {
        c.size[0] = float(t.Width());
        c.size[1] = float(t.Height());
        c.size[2] = 1.0f / c.size[0];
        c.size[3] = 1.0f / c.size[1];
    }
}

bool SceneBuffers::ClipToEyeRelativeWorld(const Video::SceneCamera& camera, float (&out)[16])
{
    Matrix rel;
    if (!ClipToRelWorld(camera, rel))
        return false;
    Store(rel, out);
    return true;
}

bool SceneBuffers::ParseDebugView(const char* text, DebugView& out)
{
    static const std::pair<const char*, DebugView> kNames[] = {
        {"off", DebugView::Off},       {"depth", DebugView::Depth},
        {"normals", DebugView::Normals}, {"motion", DebugView::Motion},
        {"reprojection", DebugView::Reprojection}, {"objects", DebugView::Objects},
    };
    for (const auto& [name, view] : kNames)
        if (_stricmp(text, name) == 0)
        {
            out = view;
            return true;
        }
    return false;
}

Rhi::Pipeline* SceneBuffers::GetPipeline(Pass pass)
{
    if (m_pipelines[pass] != nullptr || m_pipeline_failed[pass])
        return m_pipelines[pass].get();
    static constexpr Rhi::Format kFormats[kPassCount] = {Rhi::Format::R32_FLOAT, Rhi::Format::R32_FLOAT,
                                                         Rhi::Format::R16G16B16A16_FLOAT, Rhi::Format::R16G16_FLOAT,
                                                         Rhi::Format::R8G8B8A8_UNORM};
    std::vector<uint8_t> vs, ps;
    std::string error;
    const std::string pixel = "#define PASS " + std::to_string(int(pass)) + "\n" + kPixel;
    Rhi::PipelineDesc desc;
    desc.vertex_shader = &vs;
    desc.pixel_shader = &ps;
    desc.color_format = kFormats[pass];
    if (m_device->CompileShader(kVertex, false, vs, error) && m_device->CompileShader(pixel, true, ps, error))
        m_pipelines[pass] = m_device->CreatePipeline(desc);
    else
        LOG_GPU(ERROR, "Scene buffers: pass %d shader compilation failed:\n%s", int(pass), error.c_str());
    m_pipeline_failed[pass] = m_pipelines[pass] == nullptr;
    return m_pipelines[pass].get();
}

bool SceneBuffers::EnsureTextures(uint32_t width, uint32_t height)
{
    if (m_depth != nullptr && m_depth->Width() == width && m_depth->Height() == height)
        return true;
    auto make = [&](Rhi::Format format, const char* name) {
        Rhi::TextureDesc td;
        td.width = width;
        td.height = height;
        td.format = format;
        td.render_target = true;
        td.name = name;
        return m_device->CreateTexture(td);
    };
    m_depth = make(Rhi::Format::R32_FLOAT, "scene depth (copy)");
    m_linear = make(Rhi::Format::R32_FLOAT, "scene linear depth");
    m_normals = make(Rhi::Format::R16G16B16A16_FLOAT, "scene normals");
    m_motion = make(Rhi::Format::R16G16_FLOAT, "scene motion vectors");
    m_debug = make(Rhi::Format::R8G8B8A8_UNORM, "scene buffers debug view");
    // The camera history is kept: a new size (dynamic resolution) does not change the camera.
    m_exported_frame = 0;
    if (m_depth && m_linear && m_normals && m_motion && m_debug)
    {
        // Logged the first times only: dynamic resolution changes the size often.
        if (m_sizes_logged++ < 3)
            LOG_GPU(INFO, "Scene buffers: %ux%u linear depth, normals and motion vectors", width, height);
        return true;
    }
    LOG_GPU(ERROR, "Scene buffers: textures of %ux%u could not be created", width, height);
    m_depth.reset();
    return false;
}

void SceneBuffers::RunPass(Pass pass, Rhi::Texture& target, const void* constants, uint32_t constants_size,
                           const uint32_t (&indices)[kIndexCount], const Rhi::Rect* scissor)
{
    Rhi::Pipeline* pipeline = GetPipeline(pass);
    if (pipeline == nullptr)
        return; // logged once by GetPipeline
    m_device->SetRenderTarget(target, nullptr);
    m_device->SetViewport(0.0f, 0.0f, float(target.Width()), float(target.Height()));
    if (scissor != nullptr)
        m_device->SetScissor(scissor->left, scissor->top, std::min(scissor->right, int32_t(target.Width())),
                             std::min(scissor->bottom, int32_t(target.Height())));
    else
        m_device->SetScissor(0, 0, int32_t(target.Width()), int32_t(target.Height()));
    m_device->SetPipeline(*pipeline);
    m_device->SetConstants(Rhi::ConstantBlock::Vertex, constants, constants_size);
    m_device->SetConstants(Rhi::ConstantBlock::Pixel, constants, constants_size);
    m_device->SetConstants(Rhi::ConstantBlock::Shared, indices, sizeof(indices));
    m_device->Draw(3);
}

void SceneBuffers::CaptureDepth(Rhi::Texture& depth, const Rhi::Rect& rect, uint32_t width, uint32_t height,
                                Rhi::Texture* object_motion, float depth_scale, float depth_offset)
{
    if (!EnsureTextures(width, height))
        return;
    Rhi::ScopedMarker marker(*m_device, "Scene buffers: depth copy");
    PassConstants c = {};
    SetSize(c, *m_depth);
    c.params[2] = depth_scale;
    c.params[3] = depth_offset;
    const uint32_t indices[kIndexCount] = {m_device->TextureIndex(depth, Rhi::Swizzle{})};
    RunPass(kCopyDepth, *m_depth, &c, sizeof(c), indices, &rect);
    m_depth_captured = true;
    if (object_motion != nullptr)
    {
        if (m_object_motion == nullptr || m_object_motion->Width() != width || m_object_motion->Height() != height)
        {
            Rhi::TextureDesc td;
            td.width = width;
            td.height = height;
            td.format = Rhi::Format::R16G16B16A16_FLOAT;
            td.render_target = true;
            td.name = "scene object motion (copy)";
            m_object_motion = m_device->CreateTexture(td);
            if (m_object_motion == nullptr)
                return; // logged by the device; camera motion only
            const float none[4] = {0, 0, 0, 0};
            m_device->ClearTexture(*m_object_motion, none);
        }
        const int32_t right = std::min(rect.right, int32_t(width)), bottom = std::min(rect.bottom, int32_t(height));
        if (right > rect.left && bottom > rect.top && rect.left >= 0 && rect.top >= 0)
        {
            m_device->CopyTexture(*m_object_motion, uint32_t(rect.left), uint32_t(rect.top), *object_motion, uint32_t(rect.left),
                                  uint32_t(rect.top), uint32_t(right - rect.left), uint32_t(bottom - rect.top));
            m_object_captured = true;
        }
    }
}

Rhi::Texture* SceneBuffers::CopyDepthForShadows(Rhi::Texture& depth, const Rhi::Rect& rect, uint32_t width, uint32_t height,
                                                float depth_scale, float depth_offset)
{
    if (m_shadow_depth == nullptr || m_shadow_depth->Width() != width || m_shadow_depth->Height() != height)
    {
        Rhi::TextureDesc td;
        td.width = width;
        td.height = height;
        td.format = Rhi::Format::R32_FLOAT;
        td.render_target = true;
        td.name = "scene depth (copy for ray-traced shadows)";
        m_shadow_depth = m_device->CreateTexture(td);
        if (m_shadow_depth == nullptr)
            return nullptr;
    }
    Rhi::ScopedMarker marker(*m_device, "Ray-traced shadows: depth copy");
    PassConstants c = {};
    SetSize(c, *m_shadow_depth);
    c.params[2] = depth_scale;
    c.params[3] = depth_offset;
    const uint32_t indices[kIndexCount] = {m_device->TextureIndex(depth, Rhi::Swizzle{})};
    RunPass(kCopyDepth, *m_shadow_depth, &c, sizeof(c), indices, &rect);
    return m_shadow_depth.get();
}

bool SceneBuffers::Export(uint64_t frame, const float* jitter)
{
    if (m_export_tried)
        return m_exported_now;
    m_export_tried = true;
    m_exported_now = false;
    const bool captured = m_depth_captured;
    const bool object_captured = m_object_captured;
    m_depth_captured = false;
    m_object_captured = false;
    Video::SceneCamera camera;
    Matrix world_to_clip, clip_to_world;
    if (!captured || m_depth == nullptr || !Video::GetSceneCamera(frame, camera))
    {
        m_previous_camera_frame = 0;
        m_previous_front_valid = false;
        return false; // VERIFIED_NOOP: no 3D scene this frame (menu, loading screen), nothing to export.
    }
    Load(camera.world_to_clip, world_to_clip);
    if (!Invert(world_to_clip, clip_to_world))
    {
        LOG_GPU(WARN, "Scene buffers: frame %llu's camera matrix is singular, not exported", static_cast<unsigned long long>(frame));
        m_previous_camera_frame = 0;
        return false;
    }
    static_assert(sizeof(PassConstants) == sizeof(m_constants));
    PassConstants& c = *reinterpret_cast<PassConstants*>(m_constants);
    c = {};
    SetSize(c, *m_depth);
    // Relative to the eye (in double, then float), so world coordinates in the thousands keep
    // their precision: rows 0-2 of T(-eye) * clip_to_world.
    Matrix rel;
    std::memcpy(rel, clip_to_world, sizeof(rel));
    for (int r = 0; r < 3; ++r)
        for (int k = 0; k < 4; ++k)
            rel[r * 4 + k] -= double(camera.eye[r]) * clip_to_world[12 + k];
    Store(rel, c.clip_to_rel_world);
    const bool has_previous = m_previous_camera_frame != 0 && m_previous_camera_frame + 1 == frame;
    Matrix reproject = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    if (has_previous)
    {
        Matrix previous;
        Load(m_previous_camera.world_to_clip, previous);
        Multiply(previous, clip_to_world, reproject);
    }
    Store(reproject, c.clip_to_previous_clip);
    c.params[0] = float(m_debug_view);
    c.params[1] = -camera.view_to_clip[11]; // near plane of the title's projection (clip z = view z - near)
    c.jitter[0] = jitter != nullptr ? jitter[0] : 0.0f;
    c.jitter[1] = jitter != nullptr ? jitter[1] : 0.0f;
    c.jitter[2] = has_previous ? m_previous_jitter[0] : 0.0f;
    c.jitter[3] = has_previous ? m_previous_jitter[1] : 0.0f;
    m_previous_jitter[0] = c.jitter[0];
    m_previous_jitter[1] = c.jitter[1];

    m_has_object_motion = object_captured && m_object_motion != nullptr;
    uint32_t indices[kIndexCount] = {m_device->TextureIndex(*m_depth, Rhi::Swizzle{}), 0, 0, 0, 0, 0, has_previous ? 1u : 0u, 0};
    if (m_has_object_motion)
    {
        indices[8] = m_device->TextureIndex(*m_object_motion, Rhi::Swizzle{});
        indices[9] = 1;
    }
    {
        Rhi::ScopedMarker marker(*m_device, "Scene buffers: export");
        RunPass(kLinearDepth, *m_linear, &c, sizeof(c), indices);
        RunPass(kNormals, *m_normals, &c, sizeof(c), indices);
        RunPass(kMotion, *m_motion, &c, sizeof(c), indices);
    }
    if (m_exports++ == 0)
        LOG_GPU(INFO, "Scene buffers: first export in frame %llu, eye (%.1f, %.1f, %.1f), near plane %.3f",
                static_cast<unsigned long long>(frame), camera.eye[0], camera.eye[1], camera.eye[2], c.params[1]);
    m_exported_frame = frame;
    m_previous_camera = camera;
    m_previous_camera_frame = frame;
    m_has_history = has_previous;
    m_near_plane = c.params[1];
    // view_to_clip row 1 is (0, cot(fov_y / 2), 0, 0).
    m_fov_y = camera.view_to_clip[5] > 0.0f ? 2.0f * std::atan(1.0f / camera.view_to_clip[5]) : 1.0f;
    // For upscalers that take matrices (DLSS): view <-> clip, clip <-> the previous clip, and
    // the view axes (rows 0-2 of world_to_view = clip_to_view * world_to_clip: right, up and
    // forward, the projection's w being view z).
    {
        const Matrix identity = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        Matrix view_to_clip, clip_to_view, world_to_view, back;
        Load(camera.view_to_clip, view_to_clip);
        const bool view_ok = Invert(view_to_clip, clip_to_view);
        if (!view_ok)
            std::memcpy(clip_to_view, identity, sizeof(identity));
        if (!Invert(reproject, back))
            std::memcpy(back, identity, sizeof(identity));
        Store(view_to_clip, m_camera.view_to_clip);
        Store(clip_to_view, m_camera.clip_to_view);
        Store(reproject, m_camera.clip_to_prev_clip);
        Store(back, m_camera.prev_clip_to_clip);
        Multiply(clip_to_view, world_to_clip, world_to_view);
        float* axes[3] = {m_camera.right, m_camera.up, m_camera.forward};
        for (int r = 0; r < 3; ++r)
        {
            const double* row = &world_to_view[r * 4];
            const double length = std::sqrt(row[0] * row[0] + row[1] * row[1] + row[2] * row[2]);
            for (int k = 0; k < 3; ++k)
                axes[r][k] = view_ok && length > 0 ? float(row[k] / length) : (r == k ? 1.0f : 0.0f);
        }
        for (int k = 0; k < 3; ++k)
            m_camera.position[k] = camera.eye[k];
    }
    m_exported_now = true;
    return true;
}

Rhi::Texture* SceneBuffers::EndFrame(uint64_t frame, Rhi::Texture* front, const float* jitter)
{
    const bool exported = Export(frame, jitter);
    m_export_tried = false;
    m_exported_now = false;
    if (!exported || m_debug_view == DebugView::Off)
        return nullptr;
    PassConstants& c = *reinterpret_cast<PassConstants*>(m_constants);
    const bool has_previous = m_has_history;
    uint32_t indices[kIndexCount] = {m_device->TextureIndex(*m_depth, Rhi::Swizzle{}), 0, 0, 0, 0, 0, has_previous ? 1u : 0u, 0};
    if (m_debug_view == DebugView::Reprojection && front == nullptr)
        return nullptr;
    Rhi::ScopedMarker marker(*m_device, "Scene buffers: debug view");
    const bool reprojection = m_debug_view == DebugView::Reprojection;
    if (reprojection && (m_previous_front == nullptr || m_previous_front->Width() != front->Width() ||
                         m_previous_front->Height() != front->Height() || m_previous_front->GetFormat() != front->GetFormat()))
    {
        Rhi::TextureDesc td;
        td.width = front->Width();
        td.height = front->Height();
        td.format = front->GetFormat();
        td.render_target = true;
        td.name = "scene buffers previous frame";
        m_previous_front = m_device->CreateTexture(td);
        m_previous_front_valid = false;
        if (m_previous_front == nullptr)
            return nullptr;
    }
    indices[1] = m_device->TextureIndex(*m_linear, Rhi::Swizzle{});
    indices[2] = m_device->TextureIndex(*m_normals, Rhi::Swizzle{});
    indices[3] = m_device->TextureIndex(*m_motion, Rhi::Swizzle{});
    if (m_has_object_motion)
    {
        indices[8] = m_device->TextureIndex(*m_object_motion, Rhi::Swizzle{});
        indices[9] = 1;
    }
    if (reprojection)
    {
        indices[4] = m_device->TextureIndex(*front, Rhi::Swizzle{});
        indices[5] = m_device->TextureIndex(*m_previous_front, Rhi::Swizzle{});
        indices[6] = has_previous && m_previous_front_valid ? 1u : 0u;
        indices[7] = m_device->SamplerIndex(Rhi::SamplerDesc{}); // bilinear, clamped
    }
    RunPass(kDebug, *m_debug, &c, sizeof(c), indices);
    if (reprojection)
    {
        m_device->CopyTexture(*m_previous_front, 0, 0, *front, 0, 0, front->Width(), front->Height());
        m_previous_front_valid = true;
    }
    return m_debug.get();
}
