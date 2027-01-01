#pragma once
// The shadow that a thing throws away from a lamp near it: a view from the lamp onto the thing, just as wide as the thing, and what of the world is put
// into it. (FProjectedShadowInfo)

#include "light_state.h"
#include "vector_math.h"

#include <cstdint>
#include <optional>

namespace Native::Scene
{
    struct ShadowBounds // of what throws it
    {
        Vector middle, half;
        float radius = 0;
    };

    struct ShadowLamp
    {
        Vector place;
        float reach = 0;      // Engine.PointLightComponent.Radius
        float farther = 1.1f; // ShadowRadiusMultiplier: the lamp is at least that many of the thing's radii away
    };

    // From the world, as seen from the lamp, to the shadow's picture: x and y from -1 to 1, z from 0 to 1
    struct ShadowSpace
    {
        Vector from;       // where the lamp counts as being
        Matrix thrower;    // z counts between the nearest and the farthest part of the thing
        Matrix receiver;   // and here as far as the lamp reaches
        float depth = 0;   // how far away the farthest part is
        float ratio = 1;   // its width by its height
    };

    // 824461F8, 82858070. Nothing: the thing has no size
    std::optional<ShadowSpace> SpaceOfShadow(const ShadowLamp& lamp, const ShadowBounds& of);

    struct ShadowSize
    {
        uint32_t width = 0, height = 0; // of the thing in the picture, with an edge of kShadowEdge around it
        bool shown = false;
    };
    constexpr uint32_t kShadowPicture = 800, kShadowEdge = 5; // the side of the picture of all shadows

    // 8285A298: `scale` is how many dots something of size 1 has at the distance 1, `distance` is that of the thing's middle, along the look.
    // `least`, `most` and `fades` are the lamp's MinShadowResolution, MaxShadowResolution and ShadowFadeResolution, 0 for the usual ones
    ShadowSize SizeOfShadow(const ShadowSpace& space, float radius, float scale, float distance, int32_t least, int32_t most, int32_t fades);

    // 82851088: how much farther away the thing counts than it is, so that it does not throw a shadow on itself
    float ShadowBias(const ShadowSize& size);

    // 828551A0: from a dot of the picture, x and y times its distance and the distance, to a place in the shadow's picture and how deep it is there.
    // `lens`: from the eye to the screen. `back`: from the screen to the world, as seen from `eye`
    Matrix FromScreenToShadow(const ShadowSpace& space, const ShadowSize& size, const Matrix& lens, const Matrix& back, const Vector& eye);
    Matrix FromDots(const Matrix& lens); // its first step: to the screen
}
