// The PC Settings page's rows and state (see pc_settings.h).
#include "pc_settings.h"

#include "achievement_list.h"
#include "game_pause.h"
#include "log.h"
#include "photo_mode.h"
#include "port_config.h"

#include <algorithm>
#include <atomic>
#include <deque>
#include <functional>
#include <cstdlib>
#include <cctype>
#include <cstring>
#include <mutex>

namespace
{
    struct Choice
    {
        const char* text;  // shown
        const char* value; // as the file writes it
    };

    enum class Store : uint8_t
    {
        Graphics, // graphics.ini (Port::SetConfigValue)
        Owned,    // bindings.ini or audio.ini (Port::SetOwnedSetting)
        Binding,  // bindings.ini, a control's inputs
        Header,
        Info,     // read-only: what the port found (InfoValue)
    };

    struct RowDef
    {
        const char* label;
        const char* key; // the setting's name in its file
        Store store;
        std::vector<Choice> choices;
        const char* help;
        bool restart = false;
    };

    const std::vector<Choice> kOnOff = {{"Off", "off"}, {"On", "on"}};

    std::vector<Choice> Range(int first, int last, int step, const char* suffix = "")
    {
        static std::deque<std::string> texts; // kept for the program's life; a deque keeps them in place
        std::vector<Choice> out;
        for (int v = first; v <= last; v += step)
        {
            const std::string& text = texts.emplace_back(std::to_string(v) + suffix);
            const std::string& value = texts.emplace_back(std::to_string(v));
            out.push_back({text.c_str(), value.c_str()});
        }
        return out;
    }

    struct Page
    {
        const char* name;
        std::vector<RowDef> rows;
    };

#ifndef DOWNPOUR_GAME_ID
#define DOWNPOUR_GAME_ID "host"
#endif

    // The Controls page's binding rows: each bindings.ini control, labelled with what it does in
    // this game. The buttons the manual does not describe keep their pad name.
    std::vector<std::pair<const char*, const char*>> Bindings()
    {
        // The owner's control list (docs/controls.md), as in default_bindings_downpour.inc.
        if (std::string(DOWNPOUR_GAME_ID) == "downpour")
            return {{"Move forward", "MoveForward"}, {"Move back", "MoveBack"}, {"Move left", "MoveLeft"},
                    {"Move right", "MoveRight"}, {"Run", "RB"}, {"Look behind", "LB"}, {"Flashlight", "LeftStickClick"},
                    {"Zoom camera", "RightStickClick"}, {"Attack", "X"}, {"Block", "Y"}, {"Lock on, aim", "LeftTrigger"},
                    {"Throw, fire, toggle display", "RightTrigger"}, {"Interact, select", "A"}, {"Cancel, discard item", "B"},
                    {"Item menu", "DpadUp"}, {"Quick heal", "DpadRight"}, {"Holster gun", "DpadLeft"}, {"Lighter", "DpadDown"},
                    {"Pause", "Start"}, {"Journal", "Back"}, {"Walk", "Walk"}, {"Look up", "LookUp"}, {"Look down", "LookDown"},
                    {"Look left", "LookLeft"}, {"Look right", "LookRight"}, {"Menu back", "MenuBack"}};
        return {{"A button", "A"}, {"B button", "B"}, {"X button", "X"}, {"Y button", "Y"}, {"Left bumper", "LB"},
                {"Right bumper", "RB"}, {"Left trigger", "LeftTrigger"}, {"Right trigger", "RightTrigger"},
                {"Start", "Start"}, {"Back button", "Back"}, {"Left stick click", "LeftStickClick"},
                {"Right stick click", "RightStickClick"}, {"D-pad up", "DpadUp"}, {"D-pad down", "DpadDown"},
                {"D-pad left", "DpadLeft"}, {"D-pad right", "DpadRight"}, {"Move forward", "MoveForward"},
                {"Move back", "MoveBack"}, {"Move left", "MoveLeft"}, {"Move right", "MoveRight"}, {"Walk", "Walk"},
                {"Look up", "LookUp"}, {"Look down", "LookDown"}, {"Look left", "LookLeft"}, {"Look right", "LookRight"},
                {"Menu back", "MenuBack"}};
    }

    const std::vector<Page>& Pages()
    {
        static const std::vector<Page> pages = [] {
            std::vector<Page> p;
            p.push_back({"Display",
                         {
                             {"Aspect ratio", "AspectRatio", Store::Graphics,
                              {{"Match the display", "auto"}, {"16:9", "16:9"}, {"16:10", "16:10"}, {"21:9", "21:9"}, {"32:9", "32:9"}},
                              "Wider than 16:9 shows more to the sides; 16:10 shows more above and below. Menus and the HUD stay "
                              "in the centred 16:9 area.",
                              true},
                             {"Resolution", "RenderResolution", Store::Graphics,
                              {{"Match the display", "auto"}, {"720", "720"}, {"900", "900"}, {"1080", "1080"}, {"1440", "1440"},
                               {"1600", "1600"}, {"2160 (4K)", "2160"}, {"2880", "2880"}, {"4320 (8K)", "4320"}},
                              "Lines the game is drawn at; the width follows from the aspect ratio. The Xbox 360 draws 720.", true},
                             {"Borderless fullscreen", "Borderless", Store::Graphics, kOnOff,
                              "Fill the screen without a window frame. Alt+Enter or F11 also switches."},
                             {"VSync", "VSync", Store::Graphics, kOnOff,
                              "Wait for the display's refresh. Off presents at once (tearing, unless the display has VRR, "
                              "G-Sync or FreeSync)."},
                             {"Unlocked frame rate", "UnlockFrameRate", Store::Graphics, kOnOff,
                              "On: each frame is shown as soon as it is drawn. Off: the Xbox 360's 30 frames a second."},
                             {"Frame rate limit", "FrameRateLimit", Store::Graphics,
                              {{"None", "0"}, {"30", "30"}, {"60", "60"}, {"75", "75"}, {"90", "90"}, {"120", "120"}, {"144", "144"},
                               {"165", "165"}, {"240", "240"}},
                              "The most frames a second with the unlocked frame rate."},
                             {"Pause when unfocused", "PauseOnFocusLoss", Store::Graphics, kOnOff,
                              "Pause the game while its window is in the background or minimised."},
                             {"Background frame rate", "BackgroundFrameRate", Store::Graphics,
                              {{"None", "0"}, {"15", "15"}, {"30", "30"}, {"60", "60"}},
                              "The frame-rate cap in the background when the game keeps running there."},
                             {"Performance overlay", "PerformanceOverlay", Store::Graphics, kOnOff,
                              "Frame rate, frame times, 1% and 0.1% lows and video memory in the top-left corner (F3)."},
                             {"HDR", "", Store::Header, {}, ""},
                             {"HDR10 output", "HDR", Store::Graphics, kOnOff,
                              "HDR10 when Windows HDR is on for the game's display.", true},
                             {"Paper white", "PaperWhite", Store::Graphics,
                              {{"Automatic", "auto"}, {"80 nits", "80"}, {"120 nits", "120"}, {"160 nits", "160"}, {"200 nits", "200"},
                               {"240 nits", "240"}, {"300 nits", "300"}, {"400 nits", "400"}},
                              "How bright the game's white is in HDR. Automatic follows Windows' SDR content brightness."},
                             {"Peak brightness", "PeakBrightness", Store::Graphics,
                              {{"Automatic", "auto"}, {"400 nits", "400"}, {"600 nits", "600"}, {"800 nits", "800"}, {"1000 nits", "1000"},
                               {"1500 nits", "1500"}, {"2000 nits", "2000"}, {"4000 nits", "4000"}},
                              "How far the brightest highlights are expanded in HDR. Automatic: the display's peak. Raise it until the disc in the left mark is gone."},
                             {"Black level", "BlackLevel", Store::Graphics, Range(-10, 10, 1),
                              "HDR black point: below 0 lifts the darkest shades, above 0 crushes them. The disc in the right mark should be just visible."},
                         }});
            p.push_back({"Graphics",
                         {
                             {"Preset", "Preset", Store::Graphics,
                              {{"Auto", "auto"}, {"Ultra", "ultra"}, {"High", "high"}, {"Medium", "medium"}, {"Low", "low"},
                               {"Steam Deck", "steam_deck"}, {"Custom", "custom"}},
                              "Sets the upscaler, dynamic resolution and ray tracing for this GPU (Auto: chosen at every start). "
                              "Changing one of those settings makes it Custom."},
                             {"Graphics API", "Backend", Store::Graphics, {{"DirectX 12", "d3d12"}, {"Vulkan", "vulkan"}},
                              "The renderer.", true},
                             {"Upscaler", "Upscaler", Store::Graphics,
                              {{"Off", "off"}, {"AMD FSR", "fsr"}, {"Intel XeSS", "xess"}, {"NVIDIA DLSS", "dlss"}},
                              "Temporal upscaling and anti-aliasing. DLSS needs a GeForce RTX GPU."},
                             {"Upscaler mode", "UpscalerMode", Store::Graphics,
                              {{"Native", "native"}, {"Quality", "quality"}, {"Balanced", "balanced"}, {"Performance", "performance"},
                               {"Ultra performance", "ultraperformance"}},
                              "Native: anti-aliasing only. The others draw the 3D scene at a lower resolution and upscale it."},
                             {"Texture filtering", "TextureFiltering", Store::Graphics,
                              {{"Console", "game"}, {"4x", "4x"}, {"8x", "8x"}, {"16x", "16x"}},
                              "Anisotropic filtering: keeps the road and walls sharp far ahead."},
                             {"Dynamic resolution", "DynamicResolution", Store::Graphics,
                              {{"Off", "off"}, {"30 fps", "30"}, {"45 fps", "45"}, {"60 fps", "60"}, {"90 fps", "90"}, {"120 fps", "120"},
                               {"144 fps", "144"}},
                              "With an upscaler: lower the 3D resolution when the GPU cannot reach this frame rate."},
                             {"Low latency", "LowLatency", Store::Graphics, {{"Off", "off"}, {"On", "on"}, {"On + Boost", "boost"}},
                              "NVIDIA Reflex on NVIDIA GPUs, AMD Anti-Lag 2 on AMD GPUs."},
                             {"Frame generation", "FrameGeneration", Store::Graphics,
                              {{"Off", "off"}, {"AMD FSR", "fsr_2x"}, {"Intel XeSS", "xess_2x"}, {"NVIDIA DLSS 2x", "dlss_2x"},
                               {"NVIDIA DLSS 3x", "dlss_3x"}, {"NVIDIA DLSS 4x", "dlss_4x"}, {"NVIDIA DLSS 6x", "dlss_6x"}},
                              "Frames shown per frame rendered (DirectX 12). DLSS needs a GeForce RTX 40 or later; above 2x, an "
                              "RTX 50."},
                             {"DirectX 12 Agility SDK", "AgilitySdk", Store::Graphics, kOnOff,
                              "The Agility SDK runtime next to the game, for Shader Model 6.10 and newer ray queries. Off: "
                              "Windows's own DirectX 12.",
                              true},
                         }});
            p.push_back({"Ray Tracing",
                         {
                             {"Rendering tier", "RenderTier", Store::Graphics,
                              {{"Automatic", "auto"}, {"Full", "full"}, {"Ray traced", "ray_traced"}, {"Raster", "raster"}},
                              "The most this GPU is asked to do. Automatic: from what it reports. Raster: no ray tracing.", true},
                             {"Ray-traced lighting", "", Store::Header, {}, ""},
                             {"Shadows", "RtShadows", Store::Graphics, kOnOff,
                              "The sun's shadows traced, in place of the game's own. The main menu keeps the game's."},
                             {"Soft shadows", "RtSoftShadows", Store::Graphics, kOnOff,
                              "Shadows that soften with distance from what casts them, denoised by NRD SIGMA."},
                             {"Light size", "RtLightRadius", Store::Graphics,
                              {{"5 cm", "0.05"}, {"10 cm", "0.1"}, {"25 cm", "0.25"}, {"50 cm", "0.5"}, {"1 m", "1"}, {"2 m", "2"}},
                              "The radius of lamps for soft shadows. Larger: softer. The sun keeps its real size."},
                             {"Sun shadow strength", "RtSunShadowStrength", Store::Graphics,
                              {{"Automatic", "auto"}, {"25%", "25"}, {"50%", "50"}, {"75%", "75"}, {"100%", "100"}},
                              "How much light the sun's traced shadow takes away. Automatic: the sun's share of the game's own "
                              "lighting."},
                             {"Ambient occlusion", "RtAo", Store::Graphics, kOnOff, "Darkens creases and corners where light reaches less."},
                             {"Reflections", "RtReflections", Store::Graphics, kOnOff, "Shiny surfaces mirror what is around them."},
                             {"Global illumination", "RtGi", Store::Graphics, kOnOff, "Light that bounces off the ground, walls and objects."},
                             {"ReSTIR", "RtRestir", Store::Graphics, kOnOff,
                              "Reuses good light paths between pixels and frames: cleaner global illumination for the same cost."},
                             {"Path tracing", "RtPathTracing", Store::Graphics, kOnOff,
                              "Traces full light paths for the bounced light (with ReSTIR). The most demanding setting."},
                             {"Static geometry cache", "RtStaticCache", Store::Graphics, kOnOff,
                              "Keeps still geometry the camera has seen, so what is off screen still casts shadows."},
                             {"Off-screen foliage", "RtOffscreenFoliage", Store::Graphics, kOnOff,
                              "Also keeps leaves and fences the camera has seen, holes included, so trees off screen still "
                              "cast dappled shadows."},
                             {"Bounces", "RtBounces", Store::Graphics, Range(1, 8, 1),
                              "How many times a path-traced ray bounces. More: brighter, slower."},
                             {"Denoising", "", Store::Header, {}, ""},
                             {"NVIDIA NRD", "RtNrd", Store::Graphics, kOnOff,
                              "Removes the noise of traced global illumination and soft shadows."},
                             {"DLSS Ray Reconstruction", "RtRayReconstruction", Store::Graphics, kOnOff,
                              "DLSS denoises and upscales the traced lighting in one pass, in NRD's place."},
                             {"FSR Ray Regeneration", "RtRayRegeneration", Store::Graphics, kOnOff,
                              "AMD's denoiser for the traced lighting, in NRD's place."},
                             {"DXR 1.2", "", Store::Header, {}, ""},
                             {"Shader Execution Reordering", "RtSer", Store::Graphics, kOnOff,
                              "Sorts rays by what they hit before shading them. Off by default: it measured slower than without on an RTX 5090.", true},
                             {"Opacity micromaps", "OpacityMicromaps", Store::Graphics, kOnOff,
                              "Meant to speed up rays through leaves and fences. Off by default: it did not help on an RTX 5090.", true},
                             {"Neural", "", Store::Header, {}, ""},
                             {"Neural Radiance Cache", "RtNrc", Store::Graphics, kOnOff,
                              "A small neural network, trained as you play, ends path-traced rays early with the light it learnt. "
                              "Off by default: slower on an RTX 5090, with no better picture."},
                             {"Cache brightness", "RtNrcRadiance", Store::Graphics,
                              {{"0.01", "0.01"}, {"0.1", "0.1"}, {"0.5", "0.5"}, {"1", "1"}, {"2", "2"}, {"10", "10"}, {"100", "100"}},
                              "The Neural Radiance Cache's average radiance of a bright scene. Applies when the cache is next made."},
                             {"Cache detail", "RtNrcFeatureSize", Store::Graphics,
                              {{"1 cm", "0.01"}, {"2 cm", "0.02"}, {"5 cm", "0.05"}, {"10 cm", "0.1"}, {"25 cm", "0.25"}, {"1 m", "1"}},
                              "The smallest detail the cache resolves. Applies when the cache is next made."},
                             {"Neural textures", "NeuralTextures", Store::Graphics, kOnOff,
                              "Loads .ntc texture packs from the mods folder, decoded on the GPU.", true},
                             {"Neural textures as BC7", "NeuralTexturesBc7", Store::Graphics, kOnOff,
                              "Re-encodes decoded neural textures to BC7: a quarter of the video memory.", true},
                             {"SM 6.10 LinAlg", "LinAlg", Store::Info, {},
                              "Matrix hardware for neural rendering. It needs a graphics driver that offers it; nothing to switch on."},
                             {"DLSS 5 slot", "Dlss5Slot", Store::Info, {},
                              "What the launcher's DLSS 5 slot holds: no files, your files, or files Streamline loaded."},
                             {"DLSS 5", "Dlss5", Store::Graphics, kOnOff,
                              "Your own DLSS 5 files in the launcher's DLSS 5 slot. Nothing is wired until NVIDIA publishes its interface.",
                              true},
                             {"Element masks", "MaskBuffers", Store::Graphics, kOnOff,
                              "Hands frame generation and the DLSS 5 slot the picture before the HUD and masks of the HUD.", true},
                             {"Mods", "", Store::Header, {}, ""},
                             {"Material overrides", "MaterialOverrides", Store::Graphics, kOnOff,
                              "Roughness, metal and glow from material packs in the mods folder, for the traced lighting.", true},
                             {"DirectStorage", "DirectStorage", Store::Graphics, kOnOff,
                              "Streams mod texture packs through DirectStorage.", true},
                         }});
            p.push_back({"Effects",
                         {
                             {"Motion blur", "MotionBlur", Store::Graphics, kOnOff, "The blur of fast movement."},
                             {"Depth of field", "DepthOfField", Store::Graphics, kOnOff, "The blur of what is out of focus."},
                             {"Bloom", "Bloom", Store::Graphics, kOnOff, "The glow around bright lights."},
                             {"Ambient occlusion", "AmbientOcclusion", Store::Graphics, kOnOff, "The game's own darkening of corners and creases."},
                             {"Light shafts", "LightShafts", Store::Graphics, kOnOff, "Beams of light through dust and fog."},
                             {"Lens flares", "LensFlares", Store::Graphics, kOnOff, "Flares from lamps that face the camera."},
                             {"Accessibility", "", Store::Header, {}, ""},
                             {"Colour filter", "ColorFilter", Store::Graphics,
                              {{"Off", "off"}, {"Protanopia", "protanopia"}, {"Deuteranopia", "deuteranopia"}, {"Tritanopia", "tritanopia"}},
                              "Shifts colours that are hard to tell apart with a colour vision deficiency."},
                             {"Subtitle size", "SubtitleSize", Store::Graphics,
                              {{"Normal", "normal"}, {"Large", "large"}, {"Extra large", "extra_large"}},
                              "The size of the subtitles. The game's own options turn them on.", true},
                             {"Language", "Language", Store::Graphics,
                              {{"English", "english"}, {"Français", "french"}, {"Deutsch", "german"}, {"Italiano", "italian"},
                               {"Español", "spanish"}, {"Português", "portuguese"}},
                              "The language of the game's text.", true},
                             {"Photo Mode", "PhotoMode", Store::Graphics, kOnOff,
                              "F9, or Back + right stick click, freezes the game and frees the camera."},
                         }});
            p.push_back({"Audio",
                         {
                             {"Volume", "Volume", Store::Owned,
                              {{"0%", "0"}, {"10%", "0.1"}, {"20%", "0.2"}, {"30%", "0.3"}, {"40%", "0.4"}, {"50%", "0.5"},
                               {"60%", "0.6"}, {"70%", "0.7"}, {"80%", "0.8"}, {"90%", "0.9"}, {"100%", "1"}},
                              "The port's master volume, on top of the game's own volume settings."},
                             {"Dynamic range", "DynamicRange", Store::Owned,
                              {{"Home theater", "home_theater"}, {"Headphones", "headphones"}, {"Night", "night"}},
                              "Home theater: the full range. Headphones and Night bring quiet and loud sounds closer."},
                             {"Mute when unfocused", "MuteOnFocusLoss", Store::Owned, kOnOff,
                              "Silence the game while its window is in the background."},
                         }});
            Page controls{"Controls",
                          {
                              {"Mouse turns the camera", "MouseCamera", Store::Owned, kOnOff,
                               "On: moving the mouse turns the camera, as the right stick does. Off: moving the mouse does nothing."},
                              {"Mouse sensitivity", "MouseSensitivity", Store::Owned,
                               {{"0.25", "0.25"}, {"0.5", "0.5"}, {"0.75", "0.75"}, {"1", "1"}, {"1.25", "1.25"}, {"1.5", "1.5"},
                                {"2", "2"}, {"2.5", "2.5"}, {"3", "3"}, {"4", "4"}},
                               "How far the camera turns for the same mouse movement."},
                              {"Invert look", "InvertY", Store::Owned, kOnOff, "Photo Mode: mouse up looks down."},
                              {"Run", "RunMode", Store::Owned, {{"Hold", "hold"}, {"Toggle", "toggle"}},
                               "Toggle: one press starts running, the next stops. Standing still stops it too."},
                              {"Aim", "AimMode", Store::Owned, {{"Hold", "hold"}, {"Toggle", "toggle"}},
                               "Toggle: one press starts aiming, the next stops."},
                              {"Adaptive triggers", "AdaptiveTriggers", Store::Owned, kOnOff, "DualSense trigger resistance."},
                              {"Button prompts", "ButtonPrompts", Store::Owned,
                               {{"Automatic", "auto"}, {"Xbox", "xbox"}, {"PlayStation", "playstation"}, {"Keyboard and mouse", "keyboard"}},
                               "Automatic follows what you used last. Keyboard and mouse shows the keys you have bound."},
                              {"Keyboard and mouse", "", Store::Header, {}, ""},
                          }};
            // Every control of bindings.ini, with what it does in this game.
            for (const auto& [label, key] : Bindings())
                controls.rows.push_back({label, key, Store::Binding, {},
                                         "Enter or A: press the new key or mouse button. Backspace or X: unbind. Left / Right: "
                                         "the first or second input."});
            p.push_back(std::move(controls));
            p.push_back({"Achievements",
                         {
                             {"Pop-ups", "AchievementPopups", Store::Graphics, kOnOff, "Show a pop-up when an achievement unlocks."},
                             {"Pop-up position", "AchievementPosition", Store::Graphics,
                              {{"Bottom centre", "bottom_center"}, {"Bottom left", "bottom_left"}, {"Bottom right", "bottom_right"},
                               {"Top left", "top_left"}, {"Top centre", "top_center"}, {"Top right", "top_right"}},
                              "Where the pop-up appears."},
                             {"Unlock sound", "AchievementSound", Store::Graphics, kOnOff, "The chime with the pop-up."},
                             {"In the pause menu", "AchievementsInPauseMenu", Store::Graphics, kOnOff,
                              "An Achievements entry in the pause menu.", true},
                             {"PC Settings in menus", "PcSettingsInOptions", Store::Graphics, kOnOff,
                              "A PC SETTINGS entry in the main menu and the pause menu. Off: open this page with F10 or Back+Start.", true},
                         }});
            return p;
        }();
        return pages;
    }

    std::mutex g_mutex; // everything below
    std::function<std::string(const char*)> g_caps_reason; // SetCapsReason

    // An on/off value as the page writes it: the .ini files also take true / 1 and false / 0.
    std::string OnOffValue(std::string v)
    {
        if (_stricmp(v.c_str(), "true") == 0 || v == "1")
            return "on";
        if (_stricmp(v.c_str(), "false") == 0 || v == "0")
            return "off";
        return v;
    }

    bool On(const char* key)
    {
        return _stricmp(OnOffValue(Port::GetConfigValue(key)).c_str(), "on") == 0;
    }

    // Why a row cannot be changed now ("" if it can): what the GPU or backend lacks (from the
    // renderer, SetCapsReason), or a parent setting that is off.
    std::string Unavailable(const RowDef& row)
    {
        if (row.store != Store::Graphics)
            return "";
        if (g_caps_reason)
        {
            std::string why = g_caps_reason(row.key);
            if (!why.empty())
                return why;
        }
        const std::string k = row.key;
        const bool gi = On("RtGi"), pt = On("RtPathTracing");
        const std::string upscaler = Port::GetConfigValue("Upscaler");
        if (k == "RtSoftShadows" && !On("RtShadows"))
            return "Needs Shadows on.";
        if (k == "RtRestir" && pt)
            return "Always on with path tracing.";
        if (k == "RtRestir" && !gi)
            return "Needs Global illumination (or Path tracing) on.";
        if (k == "RtBounces" && !pt)
            return "Needs Path tracing on.";
        if (k == "RtNrc" && !pt)
            return "Needs Path tracing on: the cache serves path-traced rays.";
        if (k == "RtNrd" && !gi && !pt && !(On("RtShadows") && On("RtSoftShadows")))
            return "Needs Global illumination, Path tracing or Soft shadows on.";
        if (k == "RtRayReconstruction" && _stricmp(upscaler.c_str(), "dlss") != 0)
            return "Needs Upscaler: NVIDIA DLSS (Graphics page).";
        if (k == "RtRayReconstruction" && !gi && !pt)
            return "Needs Global illumination or Path tracing on.";
        if (k == "RtRayRegeneration" && _stricmp(upscaler.c_str(), "fsr") != 0)
            return "Needs Upscaler: AMD FSR (Graphics page).";
        if (k == "RtRayRegeneration" && !gi && !pt)
            return "Needs Global illumination or Path tracing on.";
        if (k == "NeuralTexturesBc7" && !On("NeuralTextures"))
            return "Needs Neural textures on.";
        if (k == "MaskBuffers" && _stricmp(Port::GetConfigValue("FrameGeneration").c_str(), "off") == 0 && !On("Dlss5"))
            return "Needs Frame generation (Graphics page) or DLSS 5 on.";
        if (k == "RtSer" && !gi && !pt)
            return "Needs Global illumination or Path tracing on: it reorders the ReSTIR sample pass.";
        if (k == "OpacityMicromaps" && !On("RtShadows") && !On("RtAo") && !On("RtReflections") && !gi && !pt)
            return "Needs a ray-traced effect on.";
        if (k == "RtSunShadowStrength" && !On("RtShadows"))
            return "Needs Shadows on.";
        if (k == "RtLightRadius" && !(On("RtShadows") && On("RtSoftShadows")))
            return "Needs Shadows and Soft shadows on.";
        if (k == "RtStaticCache" && !On("RtShadows") && !On("RtAo") && !On("RtReflections") && !gi && !pt)
            return "Needs a ray-traced effect on.";
        if (k == "RtOffscreenFoliage" && !On("RtShadows") && !On("RtAo") && !On("RtReflections") && !gi && !pt)
            return "Needs a ray-traced effect on.";
        if (k == "RtOffscreenFoliage" && !On("RtStaticCache"))
            return "Needs Static geometry cache on.";
        if ((k == "RtNrcRadiance" || k == "RtNrcFeatureSize") && (!On("RtNrc") || !pt))
            return "Needs Path tracing and Neural Radiance Cache on.";
        return "";
    }
    std::atomic<bool> g_open{false};
    std::atomic<bool> g_open_request{false};
    std::atomic<bool> g_capturing{false};
    int g_page = 0, g_row = 0, g_slot = 0;
    std::string g_status;

    const RowDef& Row(int page, int row)
    {
        return Pages()[size_t(page)].rows[size_t(row)];
    }

    int RowCount(int page)
    {
        return int(Pages()[size_t(page)].rows.size());
    }

    // The first selectable row from `row` in `direction`, or `row` if none.
    int Selectable(int page, int row, int direction)
    {
        for (int r = row; r >= 0 && r < RowCount(page); r += direction)
            if (Row(page, r).store != Store::Header)
                return r;
        return -1;
    }

    std::string InfoValue(const RowDef& row)
    {
        if (_stricmp(row.key, "Dlss5Slot") == 0)
        {
            const std::string status = Port::Dlss5Status();
            return status == "loaded" ? "Loaded" : status == "files" ? "Files present" : status.empty() ? "Not checked" : "No files";
        }
        if (_stricmp(row.key, "LinAlg") == 0)
            return Port::LinAlgAvailable() ? "Available" : "Not offered by the driver";
        return "";
    }

    std::string Value(const RowDef& row)
    {
        if (row.store == Store::Info)
            return InfoValue(row);
        const std::string v = row.store == Store::Graphics ? Port::GetConfigValue(row.key) : Port::GetOwnedSetting(row.key);
        const bool on_off = row.choices.size() == 2 && strcmp(row.choices[0].value, "off") == 0 && strcmp(row.choices[1].value, "on") == 0;
        return on_off ? OnOffValue(v) : v;
    }

    bool SameValue(const char* a, const std::string& b)
    {
        if (_stricmp(a, b.c_str()) == 0)
            return true;
        char *end_a = nullptr, *end_b = nullptr;
        const double x = strtod(a, &end_a), y = strtod(b.c_str(), &end_b);
        return *a != 0 && !b.empty() && *end_a == 0 && *end_b == 0 && x == y;
    }

    // The index of the row's current value among its choices, -1 if it is not one of them.
    int ChoiceIndex(const RowDef& row, const std::string& value)
    {
        for (size_t i = 0; i < row.choices.size(); i++)
            if (SameValue(row.choices[i].value, value))
                return int(i);
        return -1;
    }

    // A binding row's inputs ("none" when unbound).
    std::vector<std::string> Inputs(const RowDef& row)
    {
        std::vector<std::string> out;
        const std::string text = Port::GetOwnedSetting(row.key);
        if (text == "none")
            return out;
        size_t at = 0;
        while (at <= text.size())
        {
            const size_t comma = std::min(text.find(',', at), text.size());
            std::string item = text.substr(at, comma - at);
            while (!item.empty() && item.front() == ' ')
                item.erase(item.begin());
            if (!item.empty())
                out.push_back(item);
            at = comma + 1;
        }
        return out;
    }

    bool SetBinding(const RowDef& row, const std::vector<std::string>& inputs)
    {
        std::string text;
        for (const std::string& s : inputs)
            text += (text.empty() ? "" : ", ") + s;
        const bool ok = Port::SetOwnedSetting(row.key, text.empty() ? "none" : text);
        g_status = ok ? std::string(row.label) + ": " + (text.empty() ? "unbound" : text) + ", saved to bindings.ini"
                      : std::string(row.label) + ": not changed";
        LOG_PATCH(INFO, "PC Settings: %s = %s (%s)", row.key, text.c_str(), ok ? "saved" : "refused");
        return ok;
    }

    // Step a choice row's value by `step` (wrapping) and save it. Under g_mutex.
    void Step(const RowDef& row, int step)
    {
        if (row.choices.size() < 2)
            return;
        if (const std::string why = Unavailable(row); !why.empty())
        {
            g_status = std::string(row.label) + ": " + why;
            return;
        }
        const int n = int(row.choices.size());
        const int at = ChoiceIndex(row, Value(row));
        const int next = at < 0 ? 0 : ((at + step) % n + n) % n;
        const Choice& c = row.choices[size_t(next)];
        const bool ok = row.store == Store::Graphics ? Port::SetConfigValue(row.key, c.value) : Port::SetOwnedSetting(row.key, c.value);
        if (ok && row.store == Store::Graphics && _stricmp(row.key, "Borderless") == 0)
            Port::RequestBorderless(_stricmp(c.value, "on") == 0);
        const char* file = row.store == Store::Graphics ? "graphics.ini"
                           : (_stricmp(row.key, "Volume") == 0 || _stricmp(row.key, "DynamicRange") == 0 ||
                              _stricmp(row.key, "MuteOnFocusLoss") == 0)
                               ? "audio.ini"
                               : "bindings.ini";
        g_status = ok ? std::string(row.label) + ": " + c.text + ", saved to " + file + (row.restart ? " (applies after restart)" : "")
                      : std::string(row.label) + ": " + c.text + " was not accepted";
        LOG_PATCH(INFO, "PC Settings: %s = %s (%s)", row.key, c.value, ok ? "saved" : "refused");
    }
}

namespace Port::PcSettings
{
    void SetCapsReason(std::function<std::string(const char* key)> reason)
    {
        std::lock_guard lock(g_mutex);
        g_caps_reason = std::move(reason);
    }

    void RequestOpen()
    {
        g_open_request = true;
    }

    bool TakeOpenRequest()
    {
        return g_open_request.exchange(false);
    }

    void Open()
    {
        if (g_open || Port::Photo::Active() || Port::AchievementList::IsOpen())
            return;
        std::lock_guard lock(g_mutex);
        g_row = Selectable(g_page, std::min(g_row, RowCount(g_page) - 1), 1);
        g_slot = 0;
        g_status.clear();
        g_open = true;
        Kernel::SetClocksStopped(true);
        LOG_PATCH(INFO, "PC Settings: open (world frozen)");
    }

    void Close()
    {
        if (!g_open)
            return;
        g_capturing = false;
        g_open = false;
        Port::SetHdrCalibrating(false);
        Kernel::SetClocksStopped(false);
        LOG_PATCH(INFO, "PC Settings: closed");
    }

    bool IsOpen()
    {
        return g_open.load(std::memory_order_relaxed);
    }

    bool Capturing()
    {
        return g_capturing.load(std::memory_order_relaxed);
    }

    void Navigate(Nav nav)
    {
        if (!g_open)
            return;
        if (g_capturing)
        {
            if (nav == Nav::Back)
            {
                std::lock_guard lock(g_mutex);
                g_capturing = false;
                g_status = "Binding not changed";
            }
            return;
        }
        if (nav == Nav::Back)
        {
            Close();
            return;
        }
        std::lock_guard lock(g_mutex);
        const int pages = int(Pages().size());
        switch (nav)
        {
        case Nav::PrevPage:
        case Nav::NextPage:
            g_page = (g_page + (nav == Nav::NextPage ? 1 : -1) + pages) % pages;
            g_row = Selectable(g_page, 0, 1);
            g_slot = 0;
            g_status.clear();
            return;
        case Nav::Up:
        case Nav::Down:
        {
            const int direction = nav == Nav::Down ? 1 : -1;
            int next = Selectable(g_page, g_row + direction, direction);
            if (next < 0) // wrap around
                next = Selectable(g_page, direction > 0 ? 0 : RowCount(g_page) - 1, direction);
            g_row = next;
            return;
        }
        default:
            break;
        }
        const RowDef& row = Row(g_page, g_row);
        if (row.store == Store::Binding)
        {
            if (nav == Nav::Left || nav == Nav::Right)
                g_slot = nav == Nav::Right ? 1 : 0;
            else if (nav == Nav::Accept)
            {
                g_capturing = true;
                g_status = std::string("Press a key or mouse button for ") + row.label + " (Escape: cancel)";
            }
            else if (nav == Nav::Clear)
            {
                std::vector<std::string> inputs = Inputs(row);
                if (size_t(g_slot) < inputs.size())
                {
                    inputs.erase(inputs.begin() + g_slot);
                    SetBinding(row, inputs);
                }
            }
            return;
        }
        if (nav == Nav::Left)
            Step(row, -1);
        else if (nav == Nav::Right || nav == Nav::Accept)
            Step(row, 1);
    }

    bool Point(int row, int slot)
    {
        if (!g_open || g_capturing)
            return false;
        std::lock_guard lock(g_mutex);
        if (row < 0 || row >= RowCount(g_page) || Row(g_page, row).store == Store::Header)
            return false;
        const int new_slot = slot >= 0 && Row(g_page, row).store == Store::Binding ? slot : g_slot;
        if (row == g_row && new_slot == g_slot)
            return false;
        if (row != g_row && slot < 0)
            g_slot = 0;
        else
            g_slot = new_slot;
        g_row = row;
        return true;
    }

    void ShowPage(int page)
    {
        if (!g_open || g_capturing)
            return;
        std::lock_guard lock(g_mutex);
        if (page < 0 || page >= int(Pages().size()) || page == g_page)
            return;
        g_page = page;
        g_row = Selectable(g_page, 0, 1);
        g_slot = 0;
        g_status.clear();
    }

    void Capture(bool mouse, uint32_t code, const std::string& name)
    {
        (void)mouse;
        (void)code;
        if (!g_capturing || name.empty())
            return;
        std::lock_guard lock(g_mutex);
        g_capturing = false;
        const RowDef& row = Row(g_page, g_row);
        std::vector<std::string> inputs = Inputs(row);
        // The selected slot takes the input; an input already in the other slot moves.
        std::erase_if(inputs, [&](const std::string& s) { return _stricmp(s.c_str(), name.c_str()) == 0; });
        if (size_t(g_slot) < inputs.size())
            inputs[size_t(g_slot)] = name;
        else
            inputs.push_back(name);
        if (inputs.size() > 2)
            inputs.resize(2);
        SetBinding(row, inputs);
    }

    View Snapshot()
    {
        View v;
        std::lock_guard lock(g_mutex);
        for (const Page& p : Pages())
            v.pages.push_back(p.name);
        v.page = g_page;
        v.selected = g_row;
        v.slot = g_slot;
        v.capturing = g_capturing;
        v.status = g_status;
        v.title = DOWNPOUR_GAME_TITLE;
        for (char& c : v.title)
            c = char(toupper(static_cast<unsigned char>(c)));
        v.title += " // PC PORT";
        for (const RowDef& row : Pages()[size_t(g_page)].rows)
        {
            RowView r;
            r.label = row.label;
            r.header = row.store == Store::Header;
            r.binding = row.store == Store::Binding;
            r.restart = row.restart;
            if (r.binding)
            {
                const std::vector<std::string> inputs = Inputs(row);
                r.value = inputs.size() > 0 ? inputs[0] : "";
                r.value2 = inputs.size() > 1 ? inputs[1] : "";
            }
            else if (!r.header)
            {
                const std::string value = Value(row);
                const int at = ChoiceIndex(row, value);
                r.value = at >= 0 ? row.choices[size_t(at)].text : value;
                r.reason = Unavailable(row);
                r.can_change = row.choices.size() > 1 && r.reason.empty();
            }
            v.rows.push_back(std::move(r));
        }
        if (g_row >= 0 && g_row < RowCount(g_page))
        {
            const RowDef& row = Row(g_page, g_row);
            // The HDR calibration marks (presenter.cpp) are drawn while an HDR level row is
            // selected, so the level can be set against them.
            const bool hdr_level = Port::GetHdrDisplay().active && row.store == Store::Graphics && (_stricmp(row.key, "PaperWhite") == 0 ||
                                                                    _stricmp(row.key, "PeakBrightness") == 0 ||
                                                                    _stricmp(row.key, "BlackLevel") == 0);
            if (Port::HdrCalibrating() != (hdr_level && g_open))
                Port::SetHdrCalibrating(hdr_level && g_open);
            v.help = row.help;
            if (row.restart)
                v.help += " Applies after restart.";
            if (const std::string why = Unavailable(row); !why.empty())
                v.help = "Unavailable: " + why + " " + v.help;
        }
        return v;
    }
}
