#pragma once
// The last steps from the lit scene to the picture that a window shows: the effect that mixes tones, and the smoothing of edges (the original's chain of a
// player holds OurEngine.OurUberPostProcessEffect and Engine.FXAA3PostProcess).

#include "fields.h"
#include "shader_values.h"

#include <array>
#include <functional>
#include <string>
#include <vector>

namespace Native::Scene
{
    // What OurUberPostProcessEffect holds (82A19808 and its fifteen likes copy it), and the view's own colors (8269E2E0)
    struct Finish
    {
        bool colors = false, film_tones = false, bloom = false, blur = false, wet = false; // which steps there are: each choice has a shader of its own
        Vector shadows, high{ 1, 1, 1 }, middle{ 1, 1, 1 };
        float less_color = 0;                      // 0 to 1
        float dark_edges = 0, dark_edges_size = 0; // DarkeningStrength, DarkeningSize
        Color scale{ 1, 1, 1, 1 }, over{};         // the camera's: ColorScale; FadeColor and how much of it
        float gamma = 2.2f;
        bool smooth = false; // FXAA3PostProcess

        std::string ShaderKind() const;                           // 82A13788
        void Fill(const CompiledShader& pixels, Constants& values) const; // 82405FC8, 82405C70 and 82A19970
    };

    // From the first player's chain and camera. `trouble` hears of effects that are not drawn.
    Finish FinishOf(ScriptMachine& m, const std::function<void(const std::string&)>& trouble);

    // What the console did to every picture on its way to the television: from the curve of sRGB to that of BT.709 (the game's Direct3D sets it up when it starts;
    // the reference build logs the same numbers). 10 bits each for red, green and blue, as Rhi::Device::SetGammaRamp takes them.
    std::array<uint32_t, 256> ScreenRamp();
}
