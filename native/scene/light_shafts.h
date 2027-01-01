#pragma once
// Shafts of light: the bright parts of the scene around a lamp (Engine.LightComponent with bRenderLightShafts), smeared away from it, and darkness
// where something stands before it. Made in a picture a quarter as wide and high, and laid over the scene.

#include "shader_values.h"
#include "vector_math.h"

#include <cstdint>
#include <optional>

namespace Native
{
    class ScriptMachine;
    class ScriptObject;
}

namespace Native::Scene
{
    struct LightShafts
    {
        static constexpr uint32_t kSmaller = 4; // that many times

        bool has_place = false;         // not as far away as the sun
        Color middle{};                 // TextureSpaceBlurOrigin: where the lamp is on the picture, as high as it is wide
        Color place{};                  // WorldSpaceBlurOriginAndRadius
        Color eye{};                    // WorldSpaceCameraPositionAndDistance
        Color inside{};                 // UVMinMax
        Color shape{};                  // AspectRatioAndInvAspectRatio
        Color how{};                    // LightShaftParameters: 1 / how far behind things are bright at all, how bright, how far it is smeared, how dark at the darkest
        Color tint{};                   // BloomTintAndThreshold
        float least = 0;                // BloomScreenBlendThreshold
        float faded = 0;                // DistanceFade: 1 is not seen any more

        void Fill(const CompiledShader& pixels, Constants& values) const; // 82820010, without the pictures
    };

    // 82821378: those of `light`, seen from `eye` in a picture of that size. None if it has none, is behind the eye or too far away
    std::optional<LightShafts> ShaftsOf(ScriptMachine& m, ScriptObject& light, const Vector& eye, const Matrix& onto_screen, uint32_t width, uint32_t height);
}
