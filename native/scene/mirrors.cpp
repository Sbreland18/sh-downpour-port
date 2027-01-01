#include "mirrors.h"

#include "fields.h"
#include "scalar_math.h"

#include <algorithm>
#include <cmath>

namespace Native::Scene
{
    Color FlatInView(const Color& flat, const Matrix& from_world)
    {
        const auto& a = from_world.m;
        // 823D2450: how directions that stand on something turn when it does
        const auto less = [](float x, float y, float z, float w) { return MulSub(x, y, z * w); };
        const float t[3][3] = { { less(a[1][1], a[2][2], a[1][2], a[2][1]), less(a[2][0], a[1][2], a[1][0], a[2][2]), less(a[1][0], a[2][1], a[2][0], a[1][1]) },
                                { less(a[0][2], a[2][1], a[0][1], a[2][2]), less(a[0][0], a[2][2], a[0][2], a[2][0]), less(a[0][1], a[2][0], a[0][0], a[2][1]) },
                                { less(a[0][1], a[1][2], a[0][2], a[1][1]), less(a[0][2], a[1][0], a[0][0], a[1][2]), less(a[0][0], a[1][1], a[0][1], a[1][0]) } };
        const auto [x, y, z, w] = flat;
        float up[3] = { MulAdd(t[0][0], x, MulAdd(t[1][0], y, t[2][0] * z)), MulAdd(t[2][1], z, MulAdd(t[1][1], y, t[0][1] * x)), MulAdd(t[2][2], z, MulAdd(t[1][2], y, t[0][2] * x)) };
        const float square = MulAdd(up[0], up[0], MulAdd(up[2], up[2], up[1] * up[1]));
        const float size = a[0][0] * t[0][0] + a[0][1] * t[0][1] + a[0][2] * t[0][2];
        for (float& one : up)
        {
            one = square > 1e-8f ? one * float(1 / std::sqrt(double(square))) : 0;
            if (size < 0)
                one *= -1;
        }
        const float there[3] = { x * w, y * w, z * w };
        float at[3];
        for (size_t i = 0; i < 3; i++)
            at[i] = MulAdd(a[0][i], there[0], MulAdd(a[2][i], there[2], a[1][i] * there[1])) + a[3][i];
        return { up[0], up[1], up[2], MulAdd(at[0], up[0], MulAdd(at[2], up[2], at[1] * up[1])) };
    }

    Matrix LensFrom(const Matrix& lens, const Color& flat)
    {
        const auto sign = [](float x) { return x > 0 ? 1.0f : x >= 0 ? 0.0f : -1.0f; };
        const float up = sign(flat[1]) / lens.m[1][1], aside = sign(flat[0]) / lens.m[0][0], deep = (1 - lens.m[2][2]) * (-1 / lens.m[3][2]);
        const float scale = 1 / (MulAdd(flat[0], aside, MulAdd(flat[1], up, flat[3] * deep)) + flat[2]); // one corner of what the lens sees is as deep as before
        Matrix from = lens;
        from.m[0][2] = flat[0] * scale, from.m[1][2] = flat[1] * scale, from.m[2][2] = flat[2] * scale, from.m[3][2] = -(flat[3] * scale);
        return from;
    }

    Seeing InMirror(const Seeing& eye, const Color& flat)
    {
        const auto [x, y, z, w] = flat;
        Matrix over;
        over.m = { { { 1 - 2 * x * x, -2 * x * y, -2 * x * z, 0 }, { -2 * x * y, 1 - 2 * y * y, -2 * y * z, 0 }, { -2 * x * z, -2 * y * z, 1 - 2 * z * z, 0 }, { 0, 0, 0, 1 } } };
        Seeing other;
        const float twice = 2 * (eye.eye.x * x + eye.eye.y * y + eye.eye.z * z - w);
        other.eye = { eye.eye.x - twice * x, eye.eye.y - twice * y, eye.eye.z - twice * z };
        other.axes = over * eye.axes, other.turned = !eye.turned;
        other.lens = LensFrom(eye.lens, FlatInView(flat, other.FromWorld()));
        return other;
    }

    Color FlatOf(ScriptMachine& m, ScriptObject& mirror)
    {
        ScriptObject* const owner = m.Use(Field<ScriptObject*>(m, mirror, u"Owner"));
        Vector up{ 0, 0, 1 };
        if (owner) // 8234FF38
        {
            const Matrix axes = Matrix::FromRotationAndOrigin(Field<Rotator>(m, *owner, u"Rotation"), {});
            up = { axes.m[0][0], axes.m[0][1], axes.m[0][2] };
        }
        const Vector at = owner ? Field<Vector>(m, *owner, u"Location") : Vector{};
        up.Normalize();
        return { up.x, up.y, up.z, MulAdd(up.x, at.x, MulAdd(at.y, up.y, at.z * up.z)) };
    }

    Seeing ThroughCamera(ScriptMachine& m, ScriptObject& camera)
    {
        const Matrix& from_world = Field<Matrix>(m, camera, u"ViewMatrix");
        const Matrix back = from_world.Inverse();
        Seeing seen;
        seen.eye = { back.m[3][0], back.m[3][1], back.m[3][2] };
        seen.axes = from_world, seen.lens = Field<Matrix>(m, camera, u"ProjMatrix");
        seen.axes.m[3] = { 0, 0, 0, 1 };
        return seen;
    }

    bool IsDue(ScriptMachine& m, ScriptObject& capture, float last, float now, const Vector& eye)
    {
        const float often = Field<float>(m, capture, u"FrameRate") + 1, between = often > 0 ? 1 / often : 0; // 826B5840, 826BBF98
        last = now - last >= 0 ? last : now;
        if (ScriptObject* const owner = m.Use(Field<ScriptObject*>(m, capture, u"Owner")))
        {
            if (Field<bool>(m, capture, u"bSkipUpdateIfOwnerOccluded") && now - Field<float>(m, *owner, u"LastRenderTime") > 1)
                return false;
            const float reach = Field<float>(m, capture, u"MaxUpdateDist");
            const Vector& at = Field<Vector>(m, *owner, u"Location");
            const float x = at.x - eye.x, y = at.y - eye.y, z = at.z - eye.z;
            if (reach * reach > 0 && MulAdd(y, y, MulAdd(z, z, x * x)) > reach * reach)
                return false;
        }
        return (between == 0 && last == 0) || (between > 0 && now - last >= between);
    }

    Shown ShownIn(ScriptMachine& m, ScriptObject& capture)
    {
        enum : uint8_t { Lit, Unlit, LitNoShadows, Wire }; // ESceneCaptureViewMode
        const uint8_t mode = Field<uint8_t>(m, capture, u"ViewMode");
        return { mode != Unlit && mode != Wire, mode == Lit || mode > Wire, Field<bool>(m, capture, u"bEnableFog"), mode != Wire && Field<bool>(m, capture, u"bEnablePostProcess") };
    }
}
