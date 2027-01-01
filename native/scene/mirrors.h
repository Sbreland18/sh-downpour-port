#pragma once
// Pictures that the scene is drawn into before it is drawn itself: what a mirror shows (Engine.SceneCaptureReflectComponent) and what a camera in the level
// sees (Engine.SceneCapture2DComponent).

#include "shader_values.h"
#include "vector_math.h"

#include <optional>

namespace Native
{
    class ScriptMachine;
    class ScriptObject;
}

namespace Native::Scene
{
    // How the scene looks from somewhere: places that count from the eye, along the eye's axes (right, up, ahead), then through the lens
    struct Seeing
    {
        Vector eye;
        Matrix axes, lens;
        bool turned = false; // left and right are the other way round, as in a mirror

        Matrix FromWorld() const { return Matrix::FromRotationAndOrigin({}, { -eye.x, -eye.y, -eye.z }) * axes; }
    };

    // `flat`: where x * flat[0] + y * flat[1] + z * flat[2] is flat[3]
    Color FlatInView(const Color& flat, const Matrix& from_world); // 823D2530: the same one, along the axes of an eye
    Matrix LensFrom(const Matrix& lens, const Color& flat);        // 826BBD88: a lens that sees only what is behind that one

    Seeing InMirror(const Seeing& eye, const Color& flat);        // 826B5C18
    Color FlatOf(ScriptMachine& m, ScriptObject& mirror);         // 826B5840: that of Engine.SceneCaptureReflectComponent
    Seeing ThroughCamera(ScriptMachine& m, ScriptObject& camera); // 826B3480, 826B3960: of Engine.SceneCapture2DComponent

    // 826B2F30: whether its picture is drawn again at `now`, when that was last done at `last`, with an eye there
    bool IsDue(ScriptMachine& m, ScriptObject& capture, float last, float now, const Vector& eye);

    // What is drawn in it: 826B2D38
    struct Shown
    {
        bool lights = true, shadows = true, fog = false, effects = false;
    };
    Shown ShownIn(ScriptMachine& m, ScriptObject& capture);
}
