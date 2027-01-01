#pragma once
// The last steps from the lit scene to the picture that a window shows: the effect that mixes tones, and the smoothing of edges (the original's chain of a
// player holds OurEngine.OurUberPostProcessEffect and Engine.FXAA3PostProcess).

#include "fields.h"
#include "shader_values.h"

#include <array>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace Native::Scene
{
    // What OurUberPostProcessEffect holds (82A19808 and its fifteen likes copy it), and the view's own colors (8269E2E0)
    struct BlurTap // one look at a picture while it is blurred along a line
    {
        float weight = 0, along = 0; // in dots
        bool operator==(const BlurTap&) const = default;
    };
    std::vector<BlurTap> BlurTaps(float radius, float scale);                        // 82837860
    float BlurRadius(float size, uint32_t width);                                    // 82837CA8: for a scene that wide
    std::vector<std::pair<float, float>> BloomPasses(float size);                    // 82A242D0: size and scale of each blur of what shines, one after another
    std::vector<Color> TapPlaces(const std::vector<std::pair<float, float>>& places); // as the shaders of corners have them: two in each, the second turned round

    // Blur of what is out of focus, and the shine around bright places (823D6260)
    struct Softness
    {
        float falloff = 4, size = 16, near_most = 1, far_most = 1; // FalloffExponent, BlurKernelSize, MaxNearBlurAmount, MaxFarBlurAmount
        bool on_place = false;                                     // FocusType: what is sharp is as far away as FocusPosition, otherwise FocusDistance
        float inner_radius = 2000, distance = 0;
        Vector place;
        float bloom_size = 16, bloom_scale = 1, bloom_threshold = 1, blend_threshold = 10;
        Vector bloom_tint{ 1, 1, 1 };

        std::pair<float, float> Focus(const Vector& eye, const Vector& ahead) const; // 823D64D8: how far away it is sharp, and how far around that
    };

    struct Finish
    {
        bool colors = false, film_tones = false, bloom = false, blur = false, wet = false; // which steps there are: each choice has a shader of its own
        Vector shadows, high{ 1, 1, 1 }, middle{ 1, 1, 1 };
        float less_color = 0;                      // 0 to 1
        float dark_edges = 0, dark_edges_size = 0; // DarkeningStrength, DarkeningSize
        Color scale{ 1, 1, 1, 1 }, over{};         // the camera's: ColorScale; FadeColor and how much of it
        float gamma = 2.2f;
        Softness soft;
        bool smooth = false; // FXAA3PostProcess
        std::vector<ScriptObject*> over_scene; // materials that are laid over the whole scene before all this, one after another (Engine.MaterialEffect)

        std::string ShaderKind() const;                           // 82A13788
        // The colors of film (82406B88, FLUTBlenderPixelShader<1>): what 16 x 16 x 16 even steps of red, green and blue become, red first and blue last, as bytes R, G, B, A.
        // No file of the game has a picture with other colors to blend in
        std::vector<uint32_t> FilmTones() const;
        void Fill(const CompiledShader& pixels, Constants& values, uint32_t width = 1280, uint32_t height = 720) const; // 82405FC8, 82405C70, 82A19970 and 82A242D0
    };

    // From the first player's chain and camera. `trouble` hears of effects that are not drawn.
    Finish FinishOf(ScriptMachine& m, const std::function<void(const std::string&)>& trouble);

    // What the console did to every picture on its way to the television: from the curve of sRGB to that of BT.709 (the game's Direct3D sets it up when it starts;
    // the reference build logs the same numbers). 10 bits each for red, green and blue, as Rhi::Device::SetGammaRamp takes them.
    std::array<uint32_t, 256> ScreenRamp();
}
