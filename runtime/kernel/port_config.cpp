#include "port_config.h"

#include "log.h"
#include "game_pause.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>
#include <utility>
#include <vector>

namespace Port
{
    namespace
    {
        Config g_config;
        std::atomic<bool> g_focused{true}, g_ignore_focus{false};
        std::string g_xui_schema_names, g_xui_schema_out; // set before the title starts
        std::string g_config_path;                         // set by LoadConfig
        std::vector<SettingsOwner*> g_settings_owners;     // AddSettingsOwner
        std::atomic<uint32_t> g_generation{0};              // ConfigGeneration
        std::atomic<int> g_borderless_request{-1};         // -1 none, else 0 / 1
        std::atomic<bool> g_menu_active{false};
        std::atomic<uint32_t> g_pillarboxed_picture{0}; // SetPillarboxedPicture: width << 16 | height
        std::mutex g_hdr_mutex;
        HdrDisplay g_hdr_display;
        FrameGenSupport g_frame_gen_support; // under g_hdr_mutex
        std::atomic<bool> g_hdr_calibrating{false};
        std::atomic<int> g_prompt_set{0};
        std::map<std::string, std::string> g_prompt_labels; // with g_hdr_mutex
        bool g_prompt_labels_new = false;

        constexpr char kDefaultFile[] = R"(# )" DOWNPOUR_GAME_TITLE R"( PC port graphics and frame-rate options. Edit and restart the game, or change them
# in the game: Options > PC Settings (saved here).

# on: the game draws and presents frames as fast as it can (or up to FrameRateLimit) instead of
# at its Xbox 360 pacing (30 fps). The game steps by measured time, so it plays at the same speed.
UnlockFrameRate = on

# Frame-rate cap with UnlockFrameRate = on (0 = none).
FrameRateLimit = 0

# Wait for the display's refresh. off: present at once (tearing unless the display has VRR,
# G-Sync or FreeSync).
VSync = on

# Graphics API: d3d12 or vulkan. Applied at the next start.
Backend = d3d12

# Picture aspect ratio: auto (the desktop display's), 16:9, 16:10, 21:9, 32:9 or W:H. Wider than
# 16:9 shows more to the sides (Hor+); 16:10 (Steam Deck) shows more above and below with the
# same width of view; narrower than 16:10 is kept at 16:10. Menus and the HUD stay
# in the centred 16:9 area. Applied at the next start.
AspectRatio = auto

# Lines the game is drawn at: auto (the desktop display's), or 720 to 4320 (720 is the console's).
# The width follows from AspectRatio. Applied at the next start.
RenderResolution = auto

# Anisotropic filtering, which keeps floors and walls sharp far ahead: 4x, 8x, 16x, or game (the console's).
TextureFiltering = 16x

# HDR10 output when Windows HDR is on for the game's display (off: always SDR). The game's
# picture is SDR; PaperWhite sets how bright its white is (nits; auto = Windows' "SDR content
# brightness", so the game matches the desktop), and PeakBrightness how far the brightest
# highlights are expanded (nits; auto = the display's reported peak, at most 4x PaperWhite).
# Off by default: turn it on with Windows HDR on.
HDR = off
PaperWhite = auto
PeakBrightness = auto
# Black point (PC Settings > HDR calibration): -10 lifts the darkest shades, 10 crushes them, in
# steps of half a percent; 0 = as the game draws it. HDR only.
BlackLevel = 0

# Start in borderless fullscreen (on) or in a window (off). Alt+Enter or F11 switches.
Borderless = off

# When the game window loses focus or is minimised: on pauses the game until it is back;
# off keeps it running, capped at BackgroundFrameRate (0 = no cap).
PauseOnFocusLoss = on
BackgroundFrameRate = 30

# Effects (off removes them; on is the game's own look): the blur of fast movement, what is out of
# focus, the glow around bright lights, the darkening of corners and creases, beams of light through
# the air, and lens flares. Applied at once.
MotionBlur = on
DepthOfField = on
Bloom = on
AmbientOcclusion = on
LightShafts = on
LensFlares = on

# Photo Mode: F9 (or a gamepad's Back + right stick click) freezes the game and frees the camera.
# Keys: mouse to look, WASD to move, E / Q up and down, Shift faster, Ctrl slower, Z / C roll,
# mouse wheel or - / = zoom, H HUD, B depth of field, [ / ] its strength, R reset, F9 or Escape
# to leave. Gamepad: sticks, triggers down / up, bumpers zoom, Y HUD, X depth of field,
# d-pad up / down its strength, B to leave.
PhotoMode = on

# Performance overlay in the top-left corner: frame rate, frame times, 1% and 0.1% lows, video
# memory. F3 shows or hides it while playing.
PerformanceOverlay = off

# Achievement pop-ups: on or off. AchievementPosition: bottom_center (the Xbox 360's),
# bottom_left, bottom_right, top_left, top_center or top_right. AchievementSound: the unlock chime,
# on or off. Achievements unlock and are kept either way; F4 lists them.
AchievementPopups = on
AchievementPosition = bottom_center
AchievementSound = on
# A PC SETTINGS entry in the game's main menu and pause menu: it opens the port's settings
# (display, graphics, effects, audio, controls with key bindings, achievements), saved to this
# file, bindings.ini and audio.ini; F10 or Back+Start open them too. off: the original menus.
PcSettingsInOptions = on
# An ACHIEVEMENTS entry in the pause menu (Start), under PC SETTINGS: it opens the
# achievement list; closing the list returns to the menu. off: the pause menu as on the Xbox 360.
AchievementsInPauseMenu = on

# The language of the game's text: english, french, german, italian, spanish (Latin America) or
# portuguese. Applies at the next start.
Language = english

# Ray-traced shadows (GPUs with DirectX Raytracing 1.1): the sun's shadows are traced through the
# scene, so everything drawn in it casts them. on or off.
RtShadows = off
# Ray-traced ambient occlusion: corners and creases darken where the scene closes them in.
RtAo = off
# Ray-traced reflections: shiny surfaces reflect the scene around them instead of a stand-in
# picture (the game's cube maps).
RtReflections = off
# Ray-traced global illumination: light bounces off the ground, walls and objects onto the surfaces
# around them.
RtGi = off
# For the ray-traced effects above: keep still geometry the camera has seen, so rocks, rails and
# buildings off screen still cast shadows.
RtStaticCache = on
# For RtStaticCache: also keep leaves and fences the camera has seen (their texture's holes
# included), so trees off screen still cast dappled shadows. A few MB of video memory.
RtOffscreenFoliage = off
# For RtGi: ReSTIR sampling, which reuses bounce-light samples across frames and between
# neighbouring pixels (smoother bounce light).
RtRestir = on
# For RtGi with RtRestir: NVIDIA's NRD denoiser (ReBLUR) smooths the bounce light over time and
# space, on any DirectX 12 GPU with ray tracing.
RtNrd = on
# For RtShadows: soft shadows. Each lamp is taken as a disc whose radius is RtLightRadius metres
# (0.02-2; the sun keeps its real size), sampled with one ray a pixel and denoised by NVIDIA NRD's SIGMA. Off:
# hard shadows, as the game's own.
RtSoftShadows = on
RtLightRadius = 0.1
# For RtShadows: how much of a surface's light the
# sun's shadow takes away, 10-100 (percent). auto: the sun's share of the light in the game's own
# lighting constants (sun against ambient), a weak moon at night.
RtSunShadowStrength = auto
# For RtGi with RtRestir and Upscaler = dlss (GeForce RTX): DLSS Ray Reconstruction denoises the
# bounce light as it upscales, in place of NRD.
RtRayReconstruction = on
# For RtGi with RtRestir and Upscaler = fsr (AMD Radeon RX 9000 series and later): AMD FSR Ray
# Regeneration denoises the bounce light before FSR upscales it, in place of NRD.
RtRayRegeneration = on
# Texture replacements and PBR materials (roughness, metallic, emissive) from mods\materials,
# named by each texture's identity (--dump-textures DIR lists them; docs/phase5-rt.md
# "Material overrides"). Applied at once.
MaterialOverrides = on
# Read the replacement textures with DirectStorage, in the background (applied at the next start).
DirectStorage = on
# Decode material overrides' .ntc files (NVIDIA Neural Texture Compression) on the GPU (next start).
NeuralTextures = on
# Keep the decoded neural textures as BC7 (encoded on the GPU at load): a quarter of the video
# memory of RGBA8, at a small cost in quality (next start).
NeuralTexturesBc7 = on
# Path tracing: the ray-traced GI (turned on with it, with ReSTIR) follows each light path for
# RtBounces bounces (1-8) and adds the specular reflection of glossy materials. Heavier than the
# hybrid RT above, which stays the default.
RtPathTracing = off
RtBounces = 3

# DirectX 12 Agility SDK runtime (the D3D12 folder next to the game; Windows only): on uses it,
# for Shader Model 6.10 and the newer ray-tracing queries; off uses Windows's own DirectX 12.
# Applied at the next start.
AgilitySdk = on

# Element mask buffers: each frame, the picture before the HUD is drawn and a mask of the HUD,
# handed to the upscaler's frame generation and to the DLSS 5 slot below. on / off.
MaskBuffers = off

# DXR 1.2 (ray tracing tier 1.2 GPUs and drivers): OpacityMicromaps bakes the alpha-tested
# geometry's opacity (fences, foliage) so the GPU skips the texture test where a triangle
# is wholly solid or wholly clear; RtSer runs the path tracer's bounces with Shader Execution
# Reordering (the GPU regroups its threads by what they hit, where the GPU can). on / off,
# applied at the next start.
OpacityMicromaps = off
RtSer = off

# NVIDIA Neural Radiance Cache (with RtPathTracing, NVIDIA GPUs): the GI's paths end at a small
# network the game trains as it runs, which brings in the light of the further bounces. on /
# off, applied at the next start.
RtNrc = off
# Its tuning (docs/phase5-rt.md, "Neural Radiance Cache: tuning"): the average radiance of a
# bright scene, which scales what the network sees (0.01-100), and the smallest detail it
# resolves, in metres (0.01-2). Applied when the cache is next made.
RtNrcRadiance = 1
RtNrcFeatureSize = 0.05

# DLSS 5 slot (GeForce RTX 50 only): on loads DLSS 5 files that you supply yourself, from your
# own authorised NVIDIA SDK, placed in the dlss5 folder next to the game. Nothing is included
# or downloaded. Applied at the next start.
Dlss5 = off

# Rendering tier: auto (from the GPU at start), full (RTX 50: path tracing + DLSS), ray_traced
# (ray tracing, neural rendering where the GPU supports it) or raster (the original look, no ray
# tracing). A tier above what the GPU can do falls back to the next one. Applied at the next start.
RenderTier = auto

# Temporal upscaler: off, fsr (AMD FSR), xess (Intel XeSS), both on any DirectX 12 GPU, or dlss
# (NVIDIA DLSS, GeForce RTX only). It replaces the jagged edges of the original picture.
Upscaler = off

# The upscaler's mode: native (the game's resolution, anti-aliasing only), or quality, balanced,
# performance, ultraperformance: the 3D scene is drawn at a lower resolution, each a little
# faster and softer than the one before, and upscaled. The menus and HUD stay sharp.
UpscalerMode = native

# Dynamic resolution, with an upscaler on: off, or a target frame rate (e.g. 60). When the GPU
# cannot draw the 3D scene that fast, it is drawn at a lower resolution (down to the smallest
# the upscaler takes) and upscaled; when it can, the resolution goes back up to the mode's.
DynamicResolution = off

# Lower input latency: NVIDIA Reflex on NVIDIA GPUs, AMD Anti-Lag 2 on AMD GPUs. off, on, or boost
# (also keeps the GPU clocks up: a little lower latency, more power).
LowLatency = on

# Frame generation (DirectX 12): off, or fsr (AMD FSR), xess (Intel XeSS), both on any DirectX 12
# GPU, or dlss (NVIDIA DLSS, GeForce RTX 40 and later), each optionally with _2x, _3x, _4x or _6x:
# the frames shown per frame the game renders (e.g. dlss_4x; plain fsr is fsr_2x). Above 2x only
# where the GPU allows it (DLSS on GeForce RTX 50, XeSS on Intel Arc). The HUD is kept sharp; it
# adds a little latency, so DLSS turns Reflex on and XeSS uses XeSS Low Latency while it runs.
FrameGeneration = off

# Colour filter for colour vision deficiency: off, protanopia, deuteranopia or tritanopia.
# Colours that are hard to tell apart with that deficiency are shifted towards ones that are not.
ColorFilter = off

# Subtitle size: normal, large or extra_large. Applied at the next start. The game's own options turn
# subtitles on and off.
SubtitleSize = normal

# Settings preset: auto (from the GPU, at every start),
# ultra, high, medium, low, steam_deck or custom. auto and the four levels set the upscaler, the
# dynamic resolution and the ray-traced effects for this GPU; changing one of those settings
# afterwards makes the preset custom. Choose a level in the game (PC Settings > Graphics): only auto
# is applied from this file, at every start. Choosing steam_deck in the game (PC Settings > Graphics)
# writes the settings it stands for into this file once, for the Steam Deck's 1280x800 (16:10)
# screen: Backend = vulkan, Borderless = on, AspectRatio = auto, VSync = on, FrameRateLimit = 60,
# Upscaler = fsr, UpscalerMode = quality, DynamicResolution = 60 (on Linux / SteamOS, where
# the port has no FSR: Upscaler = off, DynamicResolution = off), the ray-traced effects off,
# PerformanceOverlay = off. Each can still be changed afterwards. On the Deck's 16:10 screen
# AspectRatio = auto gives a 1280x800 picture with the same width of view (above).
# custom by default: auto and the levels from medium up turn ray-traced effects on, which are off
# until chosen.
Preset = custom
)";

        // The settings the Steam Deck preset writes (Config::Preset), as graphics.ini lines.
        // FSR only where the build has it: the pinned FidelityFX SDK ships Windows binaries,
        // so on SteamOS / Linux the Deck draws at its native 1280x800 with no upscaler (and so
        // no dynamic resolution, which scales the upscaler's input). Windows on a Deck keeps FSR.
        constexpr std::pair<const char*, const char*> kSteamDeckPreset[] = {
            {"Backend", "vulkan"},          {"Borderless", "on"},        {"AspectRatio", "auto"},
            {"VSync", "on"},                {"UnlockFrameRate", "on"},   {"FrameRateLimit", "60"},
#ifdef _WIN32
            {"Upscaler", "fsr"},            {"UpscalerMode", "quality"}, {"DynamicResolution", "60"},
#else
            {"Upscaler", "off"},            {"DynamicResolution", "off"},
#endif
            {"RtShadows", "off"},           {"RtAo", "off"},             {"RtReflections", "off"},
            {"RtGi", "off"},                {"RtPathTracing", "off"},    {"PerformanceOverlay", "off"},
        };

        std::string Trim(const std::string& s)
        {
            size_t a = 0, b = s.size();
            while (a < b && isspace(static_cast<unsigned char>(s[a])))
                a++;
            while (b > a && isspace(static_cast<unsigned char>(s[b - 1])))
                b--;
            return s.substr(a, b - a);
        }

        bool Is(const std::string& a, const char* b)
        {
            return _stricmp(a.c_str(), b) == 0;
        }

        bool ParseBool(const std::string& value, bool& out)
        {
            if (Is(value, "on") || Is(value, "true") || value == "1")
                out = true;
            else if (Is(value, "off") || Is(value, "false") || value == "0")
                out = false;
            else
                return false;
            return true;
        }

        // Nits from 80 to 10000 (the ST.2084 range); "auto" -> 0 where allowed.
        bool ParseNits(const std::string& value, bool allow_auto, float& out)
        {
            if (allow_auto && Is(value, "auto"))
            {
                out = 0.0f;
                return true;
            }
            char* end = nullptr;
            const float v = strtof(value.c_str(), &end);
            if (end == value.c_str() || *end != 0 || v < 80.0f || v > 10000.0f)
                return false;
            out = v;
            return true;
        }

        // "auto" -> 0, "W:H" -> W / H, or a plain ratio ("2.39").
        bool ParseAspect(const std::string& value, float& out)
        {
            if (Is(value, "auto"))
            {
                out = 0.0f;
                return true;
            }
            char* end = nullptr;
            const float w = strtof(value.c_str(), &end);
            if (end == value.c_str() || w <= 0)
                return false;
            float h = 1.0f;
            if (*end == ':')
            {
                const char* start = end + 1;
                h = strtof(start, &end);
                if (end == start || h <= 0)
                    return false;
            }
            if (*end != 0)
                return false;
            out = w / h;
            return out >= 0.5f && out <= 8.0f;
        }

        // Returns the number of settings that were read without a problem.
        // Every setting's value as its accepted line gave it ("on", "16:9", "dlss_4x"), by its
        // name in lower case, for the PC Settings page (GetConfigValue). Under g_values_mutex.
        std::mutex g_values_mutex;
        std::map<std::string, std::string> g_values;

        std::string Lower(std::string s)
        {
            for (char& ch : s)
                ch = char(std::tolower(static_cast<unsigned char>(ch)));
            return s;
        }

        // values: if given, each accepted line's value is recorded by its name in lower case.
        int Apply(std::istream& in, const char* source, Config& c, std::map<std::string, std::string>* values = nullptr)
        {
            int good = 0;
            std::string line;
            for (int number = 1; std::getline(in, line); number++)
            {
                line = Trim(line);
                if (line.empty() || line[0] == '#')
                    continue;
                const size_t eq = line.find('=');
                if (eq == std::string::npos)
                {
                    LOG_PATCH(WARN, "%s:%d: expected Name = value", source, number);
                    continue;
                }
                const std::string name = Trim(line.substr(0, eq)), value = Trim(line.substr(eq + 1));
                bool ok = true;
                if (Is(name, "UnlockFrameRate"))
                    ok = ParseBool(value, c.unlock_fps);
                else if (Is(name, "FrameRateLimit"))
                {
                    char* end = nullptr;
                    const float v = strtof(value.c_str(), &end);
                    ok = end != value.c_str() && v >= 0 && v <= 1000;
                    if (ok)
                        c.fps_limit = v;
                }
                else if (Is(name, "VSync"))
                    ok = ParseBool(value, c.vsync);
                else if (Is(name, "AspectRatio"))
                    ok = ParseAspect(value, c.aspect);
                else if (Is(name, "RenderResolution"))
                {
                    char* end = nullptr;
                    const unsigned long v = strtoul(value.c_str(), &end, 10);
                    if (value == "auto")
                        c.resolution = 0;
                    else if (ok = end != value.c_str() && *end == '\0' && v >= 720 && v <= 4320; ok)
                        c.resolution = unsigned(v);
                }
                else if (Is(name, "TextureFiltering"))
                {
                    const std::string v = Lower(value);
                    ok = v == "game" || v == "4x" || v == "8x" || v == "16x";
                    if (ok)
                        c.anisotropy = v == "game" ? 1u : unsigned(atoi(v.c_str()));
                }
                else if (Is(name, "Borderless"))
                    ok = ParseBool(value, c.borderless);
                else if (Is(name, "PauseOnFocusLoss"))
                    ok = ParseBool(value, c.pause_on_focus_loss);
                else if (Is(name, "BackgroundFrameRate"))
                {
                    char* end = nullptr;
                    const float v = strtof(value.c_str(), &end);
                    ok = end != value.c_str() && *end == 0 && v >= 0 && v <= 1000;
                    if (ok)
                        c.background_fps = v;
                }
                else if (Is(name, "HDR"))
                    ok = ParseBool(value, c.hdr);
                else if (Is(name, "PaperWhite"))
                    ok = ParseNits(value, true, c.paper_white);
                else if (Is(name, "PeakBrightness"))
                    ok = ParseNits(value, true, c.peak_brightness);
                else if (Is(name, "BlackLevel"))
                {
                    char* end = nullptr;
                    const long v = strtol(value.c_str(), &end, 10);
                    ok = end != value.c_str() && *end == 0 && v >= -10 && v <= 10;
                    if (ok)
                        c.black_level = int(v);
                }
                else if (Is(name, "HeadBob"))
                    ok = ParseBool(value, c.head_bob);
                else if (Is(name, "CameraShake"))
                    ok = ParseBool(value, c.camera_shake);
                else if (Is(name, "MotionBlur"))
                    ok = ParseBool(value, c.motion_blur);
                else if (Is(name, "AmbientOcclusion"))
                    ok = ParseBool(value, c.ambient_occlusion);
                else if (Is(name, "LightShafts"))
                    ok = ParseBool(value, c.light_shafts);
                else if (Is(name, "LensFlares"))
                    ok = ParseBool(value, c.lens_flares);
                else if (Is(name, "DepthOfField"))
                    ok = ParseBool(value, c.depth_of_field);
                else if (Is(name, "DamageBlur"))
                    ok = true; // an earlier port's
                else if (Is(name, "Bloom"))
                    ok = ParseBool(value, c.bloom);
                else if (Is(name, "Letterbox"))
                    ok = ParseBool(value, c.letterbox);
                else if (Is(name, "PhotoMode"))
                    ok = ParseBool(value, c.photo_mode);
                else if (Is(name, "PerformanceOverlay"))
                    ok = ParseBool(value, c.performance_overlay);
                else if (Is(name, "AchievementPopups"))
                    ok = ParseBool(value, c.achievement_popups);
                else if (Is(name, "AchievementSound"))
                    ok = ParseBool(value, c.achievement_sound);
                else if (Is(name, "PcSettingsInOptions"))
                    ok = ParseBool(value, c.pc_settings_in_options);
                else if (Is(name, "AchievementsInPauseMenu"))
                    ok = ParseBool(value, c.achievements_in_pause_menu);
                else if (Is(name, "SystemLinkOffline"))
                    ok = ParseBool(value, c.system_link_offline);
                else if (Is(name, "AchievementPosition"))
                {
                    using P = Config::PopupPosition;
                    static constexpr std::pair<const char*, P> kPositions[] = {
                        {"bottom_center", P::BottomCenter}, {"bottom_left", P::BottomLeft}, {"bottom_right", P::BottomRight},
                        {"top_left", P::TopLeft},           {"top_center", P::TopCenter},   {"top_right", P::TopRight}};
                    ok = false;
                    for (const auto& [text, position] : kPositions)
                        if (Is(value, text))
                            c.achievement_position = position, ok = true;
                }
                else if (Is(name, "RtShadows"))
                    ok = ParseBool(value, c.rt_shadows);
                else if (Is(name, "RtAo"))
                    ok = ParseBool(value, c.rt_ao);
                else if (Is(name, "RtReflections"))
                    ok = ParseBool(value, c.rt_reflections);
                else if (Is(name, "RtGi"))
                    ok = ParseBool(value, c.rt_gi);
                else if (Is(name, "RtStaticCache"))
                    ok = ParseBool(value, c.rt_static_cache);
                else if (Is(name, "RtOffscreenFoliage"))
                    ok = ParseBool(value, c.rt_offscreen_foliage);
                else if (Is(name, "RtRestir"))
                    ok = ParseBool(value, c.rt_restir);
                else if (Is(name, "RtNrd"))
                    ok = ParseBool(value, c.rt_nrd);
                else if (Is(name, "RtRayReconstruction"))
                    ok = ParseBool(value, c.rt_ray_reconstruction);
                else if (Is(name, "RtRayRegeneration"))
                    ok = ParseBool(value, c.rt_ray_regeneration);
                else if (Is(name, "MaterialOverrides"))
                    ok = ParseBool(value, c.material_overrides);
                else if (Is(name, "DirectStorage"))
                    ok = ParseBool(value, c.direct_storage);
                else if (Is(name, "NeuralTextures"))
                    ok = ParseBool(value, c.neural_textures);
                else if (Is(name, "NeuralTexturesBc7"))
                    ok = ParseBool(value, c.neural_textures_bc7);
                else if (Is(name, "RtSoftShadows"))
                    ok = ParseBool(value, c.rt_soft_shadows);
                else if (Is(name, "RtLightRadius"))
                {
                    char* end = nullptr;
                    const float v = strtof(value.c_str(), &end);
                    ok = end != value.c_str() && *end == 0 && v >= 0.02f && v <= 2.0f;
                    if (ok)
                        c.rt_light_radius = v;
                }
                else if (Is(name, "RtSunShadowStrength"))
                {
                    char* end = nullptr;
                    const float v = strtof(value.c_str(), &end);
                    if (_stricmp(value.c_str(), "auto") == 0)
                        ok = true, c.rt_sun_shadow_strength = -1.0f;
                    else
                    {
                        ok = end != value.c_str() && *end == 0 && v >= 10.0f && v <= 100.0f;
                        if (ok)
                            c.rt_sun_shadow_strength = v / 100.0f;
                    }
                }
                else if (Is(name, "AgilitySdk"))
                    ok = ParseBool(value, c.agility_sdk);
                else if (Is(name, "MaskBuffers"))
                    ok = ParseBool(value, c.mask_buffers);
                else if (Is(name, "OpacityMicromaps"))
                    ok = ParseBool(value, c.opacity_micromaps);
                else if (Is(name, "RtSer"))
                    ok = ParseBool(value, c.rt_ser);
                else if (Is(name, "RtNrc"))
                    ok = ParseBool(value, c.rt_nrc);
                else if (Is(name, "RtNrcRadiance") || Is(name, "RtNrcFeatureSize"))
                {
                    char* end = nullptr;
                    const float v = strtof(value.c_str(), &end);
                    const bool radiance = Is(name, "RtNrcRadiance");
                    ok = end != value.c_str() && *end == 0 && (radiance ? v >= 0.01f && v <= 100.0f : v >= 0.01f && v <= 2.0f);
                    if (ok)
                        (radiance ? c.rt_nrc_radiance : c.rt_nrc_feature_size) = v;
                }
                else if (Is(name, "Dlss5"))
                    ok = ParseBool(value, c.dlss5);
                else if (Is(name, "RenderTier"))
                {
                    using T = Config::RenderTier;
                    static constexpr std::pair<const char*, T> kTiers[] = {
                        {"auto", T::Auto}, {"full", T::Full}, {"ray_traced", T::RayTraced}, {"raster", T::Raster}};
                    ok = false;
                    for (const auto& [text, tier] : kTiers)
                        if (Is(value, text))
                            c.render_tier = tier, ok = true;
                }
                else if (Is(name, "RtPathTracing"))
                    ok = ParseBool(value, c.rt_path_tracing);
                else if (Is(name, "RtBounces"))
                {
                    char* end = nullptr;
                    const unsigned long v = strtoul(value.c_str(), &end, 10);
                    ok = end != value.c_str() && *end == 0 && v >= 1 && v <= 8;
                    if (ok)
                        c.rt_bounces = uint32_t(v);
                }
                else if (Is(name, "Backend"))
                {
                    ok = true;
                    if (Is(value, "d3d12"))
                        c.backend = Config::GraphicsBackend::D3D12;
                    else if (Is(value, "vulkan"))
                        c.backend = Config::GraphicsBackend::Vulkan;
                    else
                        ok = false;
                }
                else if (Is(name, "Upscaler"))
                {
                    ok = true;
                    if (Is(value, "off"))
                        c.upscaler = Config::Upscaler::Off;
                    else if (Is(value, "fsr"))
                        c.upscaler = Config::Upscaler::Fsr;
                    else if (Is(value, "xess"))
                        c.upscaler = Config::Upscaler::Xess;
                    else if (Is(value, "dlss"))
                        c.upscaler = Config::Upscaler::Dlss;
                    else
                        ok = false;
                }
                else if (Is(name, "UpscalerMode"))
                {
                    ok = true;
                    if (Is(value, "native"))
                        c.upscaler_mode = Config::UpscalerMode::Native;
                    else if (Is(value, "quality"))
                        c.upscaler_mode = Config::UpscalerMode::Quality;
                    else if (Is(value, "balanced"))
                        c.upscaler_mode = Config::UpscalerMode::Balanced;
                    else if (Is(value, "performance"))
                        c.upscaler_mode = Config::UpscalerMode::Performance;
                    else if (Is(value, "ultraperformance"))
                        c.upscaler_mode = Config::UpscalerMode::UltraPerformance;
                    else
                        ok = false;
                }
                else if (Is(name, "DynamicResolution"))
                {
                    char* end = nullptr;
                    const float v = strtof(value.c_str(), &end);
                    if (Is(value, "off"))
                        ok = true, c.dynamic_res_fps = 0.0f;
                    else
                    {
                        ok = end != value.c_str() && *end == 0 && (v == 0 || (v >= 20 && v <= 500));
                        if (ok)
                            c.dynamic_res_fps = v;
                    }
                }
                else if (Is(name, "FrameGeneration"))
                {
                    // off, or <sdk>[_<n>x] with n = 2, 3, 4 or 6.
                    std::string sdk = value, factor = "2";
                    if (const size_t u = value.find('_'); u != std::string::npos)
                    {
                        sdk = value.substr(0, u);
                        factor = value.substr(u + 1);
                        if (!factor.empty() && (factor.back() == 'x' || factor.back() == 'X'))
                            factor.pop_back();
                    }
                    const bool factor_ok = factor == "2" || factor == "3" || factor == "4" || factor == "6";
                    ok = factor_ok;
                    if (Is(sdk, "off") && value.find('_') == std::string::npos)
                        c.frame_gen = Config::FrameGen::Off;
                    else if (Is(sdk, "fsr"))
                        c.frame_gen = Config::FrameGen::Fsr;
                    else if (Is(sdk, "xess"))
                        c.frame_gen = Config::FrameGen::Xess;
                    else if (Is(sdk, "dlss"))
                        c.frame_gen = Config::FrameGen::Dlss;
                    else
                        ok = false;
                    if (ok)
                        c.frame_gen_factor = static_cast<unsigned char>(factor[0] - '0');
                }
                else if (Is(name, "LowLatency") || Is(name, "Reflex"))
                {
                    ok = true;
                    if (Is(value, "off"))
                        c.low_latency = Config::LowLatency::Off;
                    else if (Is(value, "on"))
                        c.low_latency = Config::LowLatency::On;
                    else if (Is(value, "boost"))
                        c.low_latency = Config::LowLatency::Boost;
                    else
                        ok = false;
                }
                else if (Is(name, "Preset"))
                {
                    ok = true;
                    if (Is(value, "custom"))
                        c.preset = Config::Preset::Custom;
                    else if (Is(value, "steam_deck"))
                        c.preset = Config::Preset::SteamDeck;
                    else if (Is(value, "auto"))
                        c.preset = Config::Preset::Auto;
                    else if (Is(value, "ultra"))
                        c.preset = Config::Preset::Ultra;
                    else if (Is(value, "high"))
                        c.preset = Config::Preset::High;
                    else if (Is(value, "medium"))
                        c.preset = Config::Preset::Medium;
                    else if (Is(value, "low"))
                        c.preset = Config::Preset::Low;
                    else
                        ok = false;
                }
                else if (Is(name, "Language"))
                {
                    ok = true;
                    if (Is(value, "english"))
                        c.language = 1;
                    else if (Is(value, "german"))
                        c.language = 3;
                    else if (Is(value, "french"))
                        c.language = 4;
                    else if (Is(value, "spanish"))
                        c.language = 5;
                    else if (Is(value, "italian"))
                        c.language = 6;
                    else if (Is(value, "portuguese"))
                        c.language = 9;
                    else
                        ok = false;
                }
                else if (Is(name, "SubtitleSize"))
                {
                    ok = true;
                    if (Is(value, "normal"))
                        c.subtitle_size = Config::SubtitleSize::Normal;
                    else if (Is(value, "large"))
                        c.subtitle_size = Config::SubtitleSize::Large;
                    else if (Is(value, "extra_large"))
                        c.subtitle_size = Config::SubtitleSize::ExtraLarge;
                    else
                        ok = false;
                }
                else if (Is(name, "ColorFilter"))
                {
                    ok = true;
                    if (Is(value, "off"))
                        c.color_filter = Config::ColorFilter::Off;
                    else if (Is(value, "protanopia"))
                        c.color_filter = Config::ColorFilter::Protanopia;
                    else if (Is(value, "deuteranopia"))
                        c.color_filter = Config::ColorFilter::Deuteranopia;
                    else if (Is(value, "tritanopia"))
                        c.color_filter = Config::ColorFilter::Tritanopia;
                    else
                        ok = false;
                }
                else
                {
                    LOG_PATCH(WARN, "%s:%d: unknown setting \"%s\"", source, number, name.c_str());
                    continue;
                }
                if (!ok)
                    LOG_PATCH(WARN, "%s:%d: invalid value \"%s\" for %s", source, number, value.c_str(), name.c_str());
                else
                {
                    good++;
                    if (values != nullptr)
                        (*values)[Is(name, "Reflex") ? std::string("lowlatency") : Lower(name)] = value;
                }
            }
            return good;
        }
    }

    void SetWindowFocused(bool focused)
    {
        if (g_focused.exchange(focused) != focused)
            LOG_PATCH(INFO, "Window %s", focused ? "focused" : "unfocused");
        // PauseOnFocusLoss: stop the game's clocks and hold its frames (game_pause.h,
        // patches/blitzware_common/frame_pacing.h) until the window is back; off: run on, capped at
        // BackgroundFrameRate by the frame pacing there.
        Kernel::SetGamePaused(!WindowFocused() && Config::Get().pause_on_focus_loss);
    }

    bool WindowFocused()
    {
        return g_ignore_focus.load() || g_focused.load();
    }

    void SetIgnoreFocus(bool ignore)
    {
        g_ignore_focus = ignore;
        if (ignore)
            Kernel::SetGamePaused(false); // (no Config::Get here: the command line may not have named the config folder yet)
    }

    namespace
    {
        std::atomic<bool> g_fg_generated_only{false};
    }
    void SetFrameGenGeneratedOnly(bool only)
    {
        g_fg_generated_only = only;
    }
    bool FrameGenGeneratedOnly()
    {
        return g_fg_generated_only.load();
    }

    void SetXuiSchemaDump(const std::string& names_path, const std::string& out_path)
    {
        g_xui_schema_names = names_path;
        g_xui_schema_out = out_path;
    }

    const std::string& XuiSchemaDumpNames()
    {
        return g_xui_schema_names;
    }

    const std::string& XuiSchemaDumpOut()
    {
        return g_xui_schema_out;
    }

    namespace
    {
        void (*g_preset_applier)(Config::Preset) = nullptr;
        std::mutex g_detected_mutex;
        std::string g_detected_gpu, g_detected_level;
        // The settings the presets write: changing one by hand makes the preset Custom.
        constexpr const char* kPresetSettings[] = {"Upscaler", "UpscalerMode", "DynamicResolution", "RtShadows", "RtSoftShadows",
                                                   "RtAo", "RtReflections", "RtGi", "RtRestir", "RtStaticCache", "RtPathTracing",
                                                   "RtNrd", "RtRayReconstruction", "RtRayRegeneration", "Backend", "Borderless",
                                                   "AspectRatio", "VSync", "UnlockFrameRate", "FrameRateLimit", "PerformanceOverlay"};
    }

    void SetPresetApplier(void (*applier)(Config::Preset preset))
    {
        g_preset_applier = applier;
    }

    void SetDetectedGpu(const std::string& gpu, const std::string& level)
    {
        std::lock_guard lock(g_detected_mutex);
        g_detected_gpu = gpu, g_detected_level = level;
    }

    std::string DetectedGpu()
    {
        std::lock_guard lock(g_detected_mutex);
        return g_detected_gpu;
    }

    std::string DetectedLevel()
    {
        std::lock_guard lock(g_detected_mutex);
        return g_detected_level;
    }

    namespace
    {
        std::string g_dlss5_status = "no files";
    }

    static std::atomic<bool> g_linalg{false};
    void SetLinAlgAvailable(bool available) { g_linalg = available; }
    bool LinAlgAvailable() { return g_linalg; }

    void SetDlss5Status(const std::string& status)
    {
        std::lock_guard lock(g_detected_mutex);
        g_dlss5_status = status;
    }

    std::string Dlss5Status()
    {
        std::lock_guard lock(g_detected_mutex);
        return g_dlss5_status;
    }

    uint32_t ConfigGeneration()
    {
        return g_generation.load(std::memory_order_acquire);
    }

    bool SetConfigValue(const char* name, const std::string& value, bool from_preset)
    {
        const std::string line = std::string(name) + " = " + value;
        std::istringstream in(line);
        Config c = g_config;
        std::map<std::string, std::string> values;
        if (Apply(in, "PC Settings", c, &values) != 1)
            return false;
        g_config = c;
        g_generation.fetch_add(1, std::memory_order_release);
        {
            std::lock_guard lock(g_values_mutex);
            for (auto& [key, v] : values)
                g_values[key] = v;
        }

        // Rewrite the file: the setting's line replaced, everything else kept. A key's earlier
        // name is replaced too (Reflex became LowLatency).
        if (!g_config_path.empty())
            WriteIniValue(g_config_path, name, value, Is(name, "LowLatency") ? "Reflex" : nullptr);
        // A hand-made change to a preset's setting: the preset is Custom from now on.
        if (!from_preset && g_config.preset != Config::Preset::Custom &&
            std::any_of(std::begin(kPresetSettings), std::end(kPresetSettings), [&](const char* s) { return Is(name, s); }))
        {
            LOG_PATCH(INFO, "Settings preset: %s changed by hand, the preset is now custom", name);
            SetConfigValue("Preset", "custom");
        }
        // The GPU-dependent presets: the presenter's applier writes their settings.
        if (Is(name, "Preset") && !from_preset && g_config.preset != Config::Preset::Custom &&
            g_config.preset != Config::Preset::SteamDeck)
        {
            if (g_preset_applier != nullptr)
                g_preset_applier(g_config.preset);
            else
                LOG_PATCH(WARN, "Settings preset %s: no renderer to apply it (headless run)", value.c_str());
        }
        // A preset writes its settings once (Config::Preset).
        if (Is(name, "Preset") && !from_preset && g_config.preset == Config::Preset::SteamDeck)
        {
            bool all = true;
            for (const auto& [setting, setting_value] : kSteamDeckPreset)
                all = SetConfigValue(setting, setting_value, true) && all;
            LOG_PATCH(INFO, "Settings preset: Steam Deck (16:10) applied%s; Backend applies at the next start",
                      all ? "" : " (a setting was not accepted, logged)");
        }
        return true;
    }

    void AddSettingsOwner(SettingsOwner* owner)
    {
        g_settings_owners.push_back(owner);
    }

    std::string GetConfigValue(const char* name)
    {
        std::lock_guard lock(g_values_mutex);
        const auto it = g_values.find(Lower(name));
        return it != g_values.end() ? it->second : std::string();
    }

    std::string GetOwnedSetting(const char* name)
    {
        for (const SettingsOwner* owner : g_settings_owners)
            if (std::string v = owner->GetSetting(name); !v.empty())
                return v;
        return {};
    }

    bool SetOwnedSetting(const char* name, const std::string& value)
    {
        for (SettingsOwner* owner : g_settings_owners)
            if (!owner->GetSetting(name).empty())
                return owner->SetSetting(name, value);
        return false;
    }

    bool WriteIniValue(const std::string& path, const char* name, const std::string& value, const char* old_name)
    {
        const std::string line = std::string(name) + " = " + value;
        std::vector<std::string> lines;
        {
            std::ifstream file(path);
            for (std::string l; std::getline(file, l);)
                lines.push_back(l);
        }
        bool found = false;
        for (std::string& l : lines)
        {
            const std::string t = Trim(l);
            const size_t eq = t.find('=');
            if (!t.empty() && t[0] != '#' && eq != std::string::npos &&
                (Is(Trim(t.substr(0, eq)), name) || (old_name != nullptr && Is(Trim(t.substr(0, eq)), old_name))))
            {
                l = line;
                found = true;
            }
        }
        if (!found)
            lines.push_back(line);
        std::ofstream out(path, std::ios::trunc);
        for (const std::string& l : lines)
            out << l << '\n';
        if (!out)
        {
            LOG_PATCH(WARN, "Settings: %s could not be written", path.c_str());
            return false;
        }
        LOG_PATCH(INFO, "Settings: %s saved to %s", line.c_str(), path.c_str());
        return true;
    }

    void RequestBorderless(bool on)
    {
        g_borderless_request = on ? 1 : 0;
    }

    bool TakeBorderlessRequest(bool& on)
    {
        const int r = g_borderless_request.exchange(-1);
        if (r < 0)
            return false;
        on = r != 0;
        return true;
    }

    void SetMenuActive(bool active)
    {
        g_menu_active = active;
    }

    bool MenuActive()
    {
        return g_menu_active.load();
    }

    void SetPillarboxedPicture(unsigned width, unsigned height)
    {
        g_pillarboxed_picture = (std::min(width, 0xFFFFu) << 16) | std::min(height, 0xFFFFu);
    }

    void PillarboxedPicture(unsigned& width, unsigned& height)
    {
        const uint32_t v = g_pillarboxed_picture.load(std::memory_order_relaxed);
        width = v >> 16;
        height = v & 0xFFFF;
    }

    void SetHdrDisplay(const HdrDisplay& hdr)
    {
        std::lock_guard lock(g_hdr_mutex);
        g_hdr_display = hdr;
    }

    void SetFrameGenSupport(const FrameGenSupport& support)
    {
        std::lock_guard lock(g_hdr_mutex);
        g_frame_gen_support = support;
    }

    FrameGenSupport GetFrameGenSupport()
    {
        std::lock_guard lock(g_hdr_mutex);
        return g_frame_gen_support;
    }

    HdrDisplay GetHdrDisplay()
    {
        std::lock_guard lock(g_hdr_mutex);
        return g_hdr_display;
    }

    void SetHdrCalibrating(bool on)
    {
        g_hdr_calibrating = on;
    }

    bool HdrCalibrating()
    {
        return g_hdr_calibrating.load();
    }

    void SetPromptSet(PromptSet set)
    {
        g_prompt_set = int(set);
    }

    PromptSet GetPromptSet()
    {
        return PromptSet(g_prompt_set.load());
    }

    void SetPromptLabels(std::map<std::string, std::string> labels)
    {
        std::lock_guard lock(g_hdr_mutex);
        g_prompt_labels = std::move(labels);
        g_prompt_labels_new = true;
    }

    bool TakePromptLabels(std::map<std::string, std::string>& out)
    {
        std::lock_guard lock(g_hdr_mutex);
        if (!std::exchange(g_prompt_labels_new, false))
            return false;
        out = g_prompt_labels;
        return true;
    }

    const Config& Config::Get()
    {
        return g_config;
    }

    void LoadConfig(const std::string& path)
    {
        g_config_path = path;
        Config c;
        std::map<std::string, std::string> values;
        std::istringstream defaults(kDefaultFile);
        Apply(defaults, "default graphics settings", c, &values);
        std::ifstream file(path);
        if (!file)
        {
            if (std::ofstream(path) << kDefaultFile)
                LOG_PATCH(INFO, "Graphics settings: wrote the defaults to %s", path.c_str());
            else
                LOG_PATCH(WARN, "Graphics settings: %s could not be written; using the defaults", path.c_str());
        }
        else
            Apply(file, path.c_str(), c, &values);
        g_config = c;
        {
            std::lock_guard lock(g_values_mutex);
            g_values = std::move(values);
        }
        LOG_PATCH(INFO, "Graphics settings: unlocked frame rate %s, limit %.0f fps, vsync %s; HDR %s, paper white %s, peak %s",
                  c.unlock_fps ? "on" : "off", static_cast<double>(c.fps_limit), c.vsync ? "on" : "off", c.hdr ? "on" : "off",
                  c.paper_white > 0 ? std::to_string(int(c.paper_white)).c_str() : "auto",
                  c.peak_brightness > 0 ? std::to_string(int(c.peak_brightness)).c_str() : "auto");
        if (c.black_level != 0)
            LOG_PATCH(INFO, "Graphics settings: HDR black level %+d", c.black_level);
    }

    void ResolveRenderSize(int display_width, int display_height)
    {
        Config& c = g_config;
        float aspect = c.aspect;
        const bool from_display = aspect <= 0.0f;
        if (from_display)
            aspect = display_width > 0 && display_height > 0 ? float(display_width) / float(display_height) : 16.0f / 9.0f;
        const float clamped = std::clamp(aspect, 16.0f / 10.0f, 32.0f / 9.0f);
        // The display's lines, or fewer where the picture is wider than the display.
        unsigned lines = c.resolution;
        if (lines == 0 && display_width > 0 && display_height > 0)
            lines = unsigned(std::min(display_height, int(std::lround(float(display_width) / clamped))));
        // Even sizes, and never smaller than the title's own screen (its small surfaces share the target).
        const unsigned least = std::max(Config::kTitleHeight, unsigned(std::ceil(float(Config::kTitleWidth) / clamped / 2.0f)) * 2);
        c.render_height = std::clamp(lines, least, 4320u) & ~1u;
        c.render_width = std::clamp(unsigned(std::lround(float(c.render_height) * clamped / 2.0f)) * 2, Config::kTitleWidth, 16384u);
        LOG_PATCH(INFO, "Aspect ratio %.3f (%s)%s: drawn at %u x %u", static_cast<double>(aspect),
                  from_display ? "desktop display" : "graphics.ini",
                  clamped != aspect ? (aspect < clamped ? ", below 16:10 kept at 16:10" : ", above 32:9 kept at 32:9") : "",
                  c.render_width, c.render_height);
    }
}
