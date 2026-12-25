#pragma once
// Video kernel calls (kernel_video.cpp): hooks for the renderer.

#include <cstdint>
#include <functional>
#include <vector>

namespace Video
{
    struct SwapInfo
    {
        uint64_t index; // 1-based VdSwap number
        // The front buffer VdSwap was handed (the texture fetch constant of its D3D texture
        // header, translated to a physical address as Xenia's VdSwap does), 0 if it could not
        // be read; and its size in pixels.
        uint32_t frontbuffer_physical = 0;
        uint32_t width = 0, height = 0;
    };

    // Called on the GPU command-processor thread when it reaches the swap packet that VdSwap
    // put in the command stream, i.e. in GPU order after the frame's rendering commands.
    // Set before the title starts; the headless runner sets none.
    using SwapHandler = std::function<void(const SwapInfo&)>;
    void SetSwapHandler(SwapHandler handler);

    // Called on the GPU command-processor thread while it waits: with the ring empty, and
    // during a WAIT_REG_MEM stall. The port's panels (PC Settings, the achievement list, Photo
    // Mode) stop the game clocks, and a title whose loop waits for its clock to move then swaps
    // no more (Pocketbike Racer): the handler presents the last frame again with the panel on it.
    // Set before the title starts.
    using IdleHandler = std::function<void()>;
    void SetIdleHandler(IdleHandler handler);

    // The command processor's state (ring pointers, fences, a WAIT_REG_MEM in progress, the
    // last packets), for the watchdog report.
    void LogGpuState();

    // Profiling (--frame-log): every 10 s the command-processor thread logs how its time went:
    // executing packets (translating and recording draws), stalled in WAIT_REG_MEM, and idle
    // with the ring empty (Phase 4 milestone 9).
    void SetGpuThreadProfiling(bool on);

    // The gamma ramp the title last wrote to the display controller (DC_LUT_30_COLOR, 256 entries
    // of 10-bit red, green and blue as the register holds them). False while version is current
    // (it is updated otherwise) and before the title wrote one.
    bool GetGammaRamp(uint32_t& version, uint32_t (&entries)[256]);

    // --census-registers: log each distinct colour target, resolve and texture format, exponent
    // bias and gamma ramp the title uses, once.
    void SetRegisterCensus(bool on);

    // The title wrote the ring buffer's write pointer (patches/gpu_kick.cpp): wake the
    // command-processor thread if it is waiting for work. Any guest thread.
    void NotifyRingWritten();

    // Called on the title's thread inside VdSwap, after the swap packet is written: the end of
    // frame `index`'s simulation and the start of the next (low-latency markers and the Reflex
    // wait, runtime/gpu/presenter.cpp). Set before the title starts.
    using SwapIssuedHandler = std::function<void(uint64_t index)>;
    void SetSwapIssuedHandler(SwapIssuedHandler handler);

    // Writes the 0x30-byte X_VIDEO_MODE of the presented mode (kernel_video_info.cpp); shared
    // by VdQueryVideoMode and xam's XGetVideoMode.
    void WriteVideoModeForXam(uint32_t mode);

    // Guest GPU register file (CLAUDE.md naming: Xenos register index n lives at guest
    // kRegisterBase + 4n, big-endian). Type-0/1 packets and the title's direct stores write it.
    constexpr uint32_t kRegisterBase = 0x7FC80000;
    constexpr uint32_t kRegisterCount = 0x8000;
    uint32_t ReadRegister(uint32_t index);
    // Registers first..first+count-1 into out (0 past the register file), in one pass.
    void ReadRegisters(uint32_t first, uint32_t count, uint32_t* out);
    void WriteRegister(uint32_t index, uint32_t value);
    // Consecutive registers (0x2000 and above: no write there has a side effect).
    void WriteRegisters(uint32_t first, uint32_t count, const uint32_t* values);
    // Raised by every write to the vertex (0) or pixel (1) shader's float constants. GPU thread only.
    uint32_t ShaderConstantsVersion(uint32_t pixel);

    // Rendering side of the command processor. The kernel's packet loop executes the packets
    // with CPU-visible effects itself (indirect buffers, register and memory writes, fences,
    // interrupts, waits, predication) and passes every other type-3 packet that is not
    // predicated off to the sink: draws, shader loads, constants. Without a sink (headless
    // runner, "null GPU") those packets are skipped. Called on the command-processor thread.
    class CommandSink
    {
    public:
        virtual ~CommandSink() = default;
        // data[0..count) = the packet's data dwords (host order).
        virtual void ExecutePacket(uint32_t opcode, const uint32_t* data, uint32_t count) = 0;
        // Before a ring-level indirect buffer runs: each shader it loads with IM_LOAD (its own
        // packets and those of the buffers it calls), `dwords` of microcode at `guest`, so the
        // sink can start on it ahead of the draw. Default: nothing.
        virtual void PrefetchShader(bool pixel, uint32_t guest, uint32_t dwords)
        {
            (void)pixel, (void)guest, (void)dwords;
        }
    };
    // Set before the title starts (the sink must outlive the process's GPU use).
    void SetCommandSink(CommandSink* sink);

    // VdSwap calls so far. The frame the title is building is SwapsIssued() + 1, which is also
    // the SwapInfo::index of the swap that ends it.
    uint64_t SwapsIssued();

    // The title's main scene camera of a frame, handed from the game's render thread
    // (patches/scene_camera.cpp) to the renderer, which uses it to export linear depth, normals
    // and motion vectors (runtime/gpu/scene_buffers.h). Matrices are row-major and act on
    // column vectors: clip = world_to_clip * (x, y, z, 1).
    struct SceneCamera
    {
        float world_to_clip[16] = {};
        float view_to_clip[16] = {};
        float eye[3] = {};
    };
    // Game thread: the camera of frame `frame` (SwapsIssued() + 1); replaces an earlier one.
    void SetSceneCamera(uint64_t frame, const SceneCamera& camera);
    // GPU thread, at the frame's swap: false if no camera was set for `frame` (menus, loading
    // screens) or it is too old to be kept.
    bool GetSceneCamera(uint64_t frame, SceneCamera& out);

    // The lights the title shaded the frame's objects with (patches/scene_lights.cpp), for ray
    // tracing (runtime/rt/). The engine lights each object once per light, setting that light's
    // shader parameters from a parameter block: these are the blocks, world space.
    struct SceneLight
    {
        // DirectionalProjector: transform rows 0, 1 and 3 map a world point to (u, v, w), each in
        // [0, 1] inside the lit box; the light travels along row 3 (w grows away from it).
        // Spot: a round cone along direction, from full light at cone[0] to none at cone[1] (cosines).
        enum class Type : uint8_t { Point, SpotProjector, CubeProjector, SpotProjector2, Directional, DirectionalProjector, Spot };
        Type type = Type::Point;
        bool scenery = true, characters = true; // what it may light (a title's lighting channels)
        float position[3] = {};  // world (not for Directional)
        float inv_radius = 0.0f; // fInvLightRadius (not for Directional)
        float colour[3] = {};    // vObjectLightColor
        float direction[3] = {}; // the way it travels (Directional, Spot)
        float cone[2] = {};      // Spot
        // Point and Spot: above 0, a light of Unreal Engine 3, (1 - (d / radius)^2)^falloff; 0: (1 - d / radius)^2.
        float falloff = 0.0f;
        float transform[16] = {}; // the projector's light transform (projector types), row-major
    };
    // Game thread: a light of frame `frame` (SwapsIssued() + 1), at most kMaxSceneLights each.
    constexpr size_t kMaxSceneLights = 256;
    void AddSceneLight(uint64_t frame, const SceneLight& light);
    // Whether anything takes them (ray tracing is on); set before the title starts.
    void SetSceneLightsWanted(bool wanted);
    bool SceneLightsWanted();
    // GPU thread, at the frame's swap: the frame's lights (empty if none or too old).
    void GetSceneLights(uint64_t frame, std::vector<SceneLight>& out);

    // Titles that light their objects per draw from vertex shader constants (no light objects the
    // port could read): where in the constants a draw's lights are (patches/<game>/
    // scene_lights.cpp). With ray tracing on, the GPU thread reads them from each scene-camera
    // draw and adds each light once per frame (AddSceneLight); the values are world space.
    struct LightRegisterLayout
    {
        enum class Kind : uint8_t
        {
            // A count register (x directional, y point, z spot lights), then the slots of each.
            Counted,
            // Fixed slots (colour, position or direction, attenuation each), no count: a slot
            // with a zero colour is unused; position w 0 = directional, 1 = point.
            Slots,
            // Single registers, in the object's space: a sun (direction, colour, ambient) and
            // point lights in 4x4 matrices. Taken only from draws whose shader reads all three of
            // the sun's registers: others leave an earlier draw's values there.
            Sun
        };
        Kind kind = Kind::Counted;
        uint32_t count_register = 0;   // Counted
        uint32_t directional_base = 0; // Counted: direction, colour (2 registers each)
        uint32_t directional_max = 0;
        bool direction_to_light = true; // the direction points at the light (else it is the travel)
        uint32_t point_base = 0;        // Counted: position (w 1), colour, attenuation (3 each)
        uint32_t point_max = 0;
        uint32_t slot_base = 0;         // Slots: colour, position, attenuation (3 each)
        uint32_t slot_count = 0;
        // Slots in the object's space: the registers of its object-to-clip transform (four
        // rows, clip = M * object), 0 if the slots are world space. The renderer takes it back
        // to world space with the frame's scene camera (SetSceneCamera).
        uint32_t object_to_clip_base = 0; // (Sun: always the object's space, 0 is a register)
        uint32_t sun_direction = 0, sun_colour = 0; // Sun; the ambient is ambient_register, times its w
        float ambient_shade = 1.0f; // Sun: the usual shade painted on the vertices, which scales the ambient
        uint32_t lamp_base = 0, lamp_flags = 0, lamp_count = 0; // Sun: 4 registers a lamp, a flag each
        float point_radius = 0.0f;      // the reach given to point lights (no radius in the constants);
                                        // Slots: 0 takes no point lights
        // The ambient light's colour register (0: none in these constants). With it, the sun's
        // share of a lit surface's light is measured: sun / (all the draw's lights + ambient).
        uint32_t ambient_register = 0;
    };
    // The sun's share of a lit surface's light where a layout gives no ambient register (the
    // title's own estimate, patches/<game>/scene_lights.cpp); 0: 0.55.
    void SetSunShareDefault(float share);
    float SunShareDefault();
    // What the title's scene surface holds for a colour of 1 (its shaders' last multiply): light added to
    // the picture is scaled by it.
    void SetSceneLightScale(float scale);
    float SceneLightScale();
    void SetLightRegisterLayouts(const std::vector<LightRegisterLayout>& layouts);

    // Materials with a shadow rule of their own (patches/<game>/): in shadow their own colour is
    // scaled by a colour in the pixel shader's constants and their reflections stay. Traced sun
    // shadows take that colour, weakened by how much of the picture the reflections are.
    struct ShadowMaterial
    {
        uint64_t pixel_shader = 0;     // microcode hash
        int32_t colour_register = -1;  // -1: the last one another material gave
    };
    void SetShadowMaterials(const std::vector<ShadowMaterial>& materials, float reflections); // before the first scene frame
    const std::vector<ShadowMaterial>& ShadowMaterials();
    float ShadowMaterialReflections();

    // Where a title's draws keep the light their surface gives off (patches/<game>/
    // scene_lights.cpp): a vertex constant register, or a pixel shader constant named in the
    // shader's own constant table (the renderer indexes the D3D shader containers in the
    // disc's Packages folder by microcode). With ray tracing on, each captured draw takes it (a
    // material override's Emissive wins).
    struct EmissiveSource
    {
        bool pixel_constant = false; // false: vertex register `vertex_register`
        uint32_t vertex_register = 0;
        const char* name = nullptr;  // pixel_constant: the constant's name (a float4, colour in xyz)
        float scale = 1.0f;
        float min_level = 0.0f;      // taken only if its brightest channel is at least this
    };
    void SetEmissiveSources(const std::vector<EmissiveSource>& sources);
    // GPU thread: the layouts (empty: none set).
    const std::vector<LightRegisterLayout>& LightRegisterLayouts();
    const std::vector<EmissiveSource>& EmissiveSources();
}