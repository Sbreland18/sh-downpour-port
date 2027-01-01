#include "drawn_flares.h"

#include "particle_numbers.h"
#include "scalar_math.h"

#include <algorithm>
#include <cmath>

namespace Native::Scene
{
    namespace
    {
        // A place through a matrix, each number in the order in which the original adds it up
        enum class First : uint8_t { X, Y, Z };
        float Through(const Matrix& a, const Vector& v, size_t to, First first)
        {
            const float x = a.m[0][to], y = a.m[1][to], z = a.m[2][to];
            const float sum = first == First::X ? MulAdd(z, v.z, MulAdd(y, v.y, x * v.x)) : first == First::Y ? MulAdd(z, v.z, MulAdd(x, v.x, y * v.y)) : MulAdd(x, v.x, MulAdd(y, v.y, z * v.z));
            return sum + a.m[3][to];
        }
        std::array<float, 2> OnScreen(const Matrix& onto_screen, const Vector& v) // 82823E50
        {
            const float nearer = 1 / Through(onto_screen, v, 3, First::Y);
            return { Through(onto_screen, v, 0, First::Z) * nearer, Through(onto_screen, v, 1, First::Y) * nearer };
        }

        // 82343DD8, as the original makes degrees of it
        float Degrees(float cosine)
        {
            constexpr double kPerPi = 0.3183098861837907; // 1 / pi
            return float(double(float(Acos(std::clamp(cosine, -1.0f, 1.0f))) * 180.0f) * kPerPi);
        }

        struct Numbers // 828E87B8
        {
            float from_middle = 0, from_lamp = 0;
            ScriptObject* material = nullptr;
            float scale = 0, turned = 0;
            Vector axes, offset;
            Color color{};
        };
        Numbers NumbersOf(ScriptMachine& m, EngineState& state, const Members& element, const ScriptArray& materials, const std::array<float, 2>& at, const std::array<float, 2>& lamp, float distance)
        {
            Numbers out;
            out.from_middle = std::sqrt(MulAdd(at[1], at[1], at[0] * at[0]));
            if (element.Get<bool>(u"bNormalizeRadialDistance")) // the edge of the picture is as far away in every direction
            {
                const float x = std::fabs(at[0]), y = std::fabs(at[1]), other = x > y ? std::fabs(at[1] / at[0]) : std::fabs(at[0] / at[1]);
                out.from_middle /= std::sqrt(x > y ? MulAdd(other, other, 1) : 1 + other * other);
            }
            const float x = (lamp[0] - at[0]) * 0.5f, y = (lamp[1] - at[1]) * 0.5f;
            out.from_lamp = std::sqrt(MulAdd(y, y, x * x));
            const float time = element.Get<bool>(u"bUseSourceDistance") ? out.from_lamp : out.from_middle;
            const auto number = [&](const char16_t* name, float when) { return NumberAt(m, state, element.Inside(name), when, nullptr); };
            const auto vector = [&](const char16_t* name, float when) { return VectorAt(m, state, element.Inside(name), when, nullptr); };
            const Vector bigger = vector(u"DistMap_Scale", distance), tint = vector(u"DistMap_Color", distance);
            const float stronger = number(u"DistMap_Alpha", distance);
            const int32_t which = WholeNumber(number(u"LFMaterialIndex", time));
            out.material = m.Use(reinterpret_cast<ScriptObject* const*>(materials.data)[which >= 0 && which < materials.count ? which : 0]);
            out.scale = number(u"Scaling", time);
            const Vector axes = vector(u"AxisScaling", time);
            out.axes = { axes.x * bigger.x, axes.y * bigger.y, axes.z * bigger.z };
            out.turned = number(u"Rotation", time);
            const Vector color = vector(u"Color", time);
            out.color = { color.x * tint.x, color.y * tint.y, color.z * tint.z, number(u"Alpha", time) * stronger };
            out.offset = vector(u"Offset", time);
            return out;
        }
    }

    std::optional<float> StrengthOfFlare(ScriptMachine& m, ScriptObject& flare, const FlareEye& eye)
    {
        const Matrix& stands = Field<Matrix>(m, flare, u"LocalToWorld");
        const float radius = Field<float>(m, flare, u"Radius"), outer_cone = Field<float>(m, flare, u"OuterCone");
        Vector there{ stands.m[3][0] - eye.place.x, stands.m[3][1] - eye.place.y, stands.m[3][2] - eye.place.z }, ahead = eye.ahead;
        const float distance = std::sqrt(MulAdd(there.x, there.x, MulAdd(there.z, there.z, there.y * there.y)));
        ahead.Normalize(), there.Normalize();
        const float before = MulAdd(there.x, ahead.x, MulAdd(there.z, ahead.z, there.y * ahead.y));
        if (before <= 0 || (radius != 0 && distance > radius))
            return std::nullopt;
        if (outer_cone == 0)
            return 1.0f;
        Vector shines{ stands.m[0][0], stands.m[0][1], stands.m[0][2] };
        shines.Normalize();
        // Both angles count as they lie on a map: one that the other makes up for does not weaken the glow
        const float across = MulSub(-there.y, shines.x, shines.y * -there.x), aside = MulSub(there.y, ahead.x, ahead.y * there.x);
        float from_lamp = Degrees(MulAdd(-there.x, shines.x, MulAdd(-there.z, shines.z, -there.y * shines.y))), from_eye = Degrees(before);
        if (std::fabs(from_lamp) > 90)
            return std::nullopt;
        if (across < 0)
            from_lamp = -from_lamp;
        if (aside < 0)
            from_eye = -from_eye;
        const float angle = std::fabs((from_eye + from_lamp) * Field<float>(m, flare, u"ConeFudgeFactor"));
        const float inner = std::clamp(Field<float>(m, flare, u"InnerCone"), 0.0f, 89.99f), outer = std::clamp(outer_cone, inner + 0.001f, 89.991f);
        if (angle <= inner)
            return 1.0f;
        if (angle > outer)
            return std::nullopt;
        return 1 - (angle - inner) / (outer - inner);
    }

    std::vector<DrawnFlare> SquaresOfFlare(ScriptMachine& m, EngineState& state, ScriptObject& flare, const FlareEye& eye, float strength)
    {
        std::vector<DrawnFlare> out;
        ScriptObject* const pattern = m.Use(Field<ScriptObject*>(m, flare, u"Template"));
        if (!pattern)
            return out;
        const Matrix& stands = Field<Matrix>(m, flare, u"LocalToWorld");
        const Vector lamp{ stands.m[3][0], stands.m[3][1], stands.m[3][2] };
        const Vector away{ eye.place.x - lamp.x, eye.place.y - lamp.y, eye.place.z - lamp.z };
        const float far_from_lamp = std::sqrt(MulAdd(away.x, away.x, MulAdd(away.z, away.z, away.y * away.y))), far_away = std::sqrt(MulAdd(away.y, away.y, MulAdd(away.x, away.x, away.z * away.z)));
        const std::array<float, 2> on_screen = OnScreen(eye.onto_screen, lamp);
        const Color& source = Field<Color>(m, flare, u"SourceColor");

        struct Element // 828E8AA0
        {
            int32_t which; // -1: where the lamp is
            float along;
        };
        const ScriptArray& all = Field<ScriptArray>(m, flare, u"Materials");
        const auto element = [&](int32_t which) { return which < 0 ? Inside(m, *pattern, u"SourceElement") : InList(m, *pattern, u"Reflections", Field<ScriptArray>(m, *pattern, u"Reflections"), which); };
        const auto materials = [&](int32_t which) -> const ScriptArray& { return InList(m, flare, u"Materials", all, which + 1).Get<ScriptArray>(u"ElementMaterials"); };
        std::vector<Element> order;
        for (int32_t which = -1; which < Field<ScriptArray>(m, *pattern, u"Reflections").count; which++)
        {
            if (which + 1 < all.count && element(which).Get<bool>(u"bIsEnabled") && materials(which).count > 0)
                order.push_back({ which, element(which).Get<float>(u"RayDistance") });
        }
        for (size_t last = order.size(); last > 1; last--) // 828F4A18, which halves longer lists first
            std::swap(*std::ranges::max_element(order.begin(), order.begin() + ptrdiff_t(last), std::ranges::less{}, &Element::along), order[last - 1]);

        for (const bool of_lamp : { true, false })
        {
            for (const Element& one : order)
            {
                if ((one.which < 0) != of_lamp)
                    continue;
                const Members its = element(one.which);
                const float back = 1 - one.along;
                const std::array<float, 2> at = of_lamp ? on_screen : std::array{ back * on_screen[0] - on_screen[0] * one.along, back * on_screen[1] - on_screen[1] * one.along };
                const Numbers numbers = NumbersOf(m, state, its, materials(one.which), at, on_screen, of_lamp ? far_from_lamp : far_away);
                DrawnFlare& square = out.emplace_back();
                square.material = numbers.material;
                square.world = of_lamp ? stands : Matrix::FromRotationAndOrigin({}, {});
                square.in_front = Field<uint8_t>(m, *pattern, of_lamp ? u"SourceDPG" : u"ReflectionsDPG") > 1; // SDPG_World
                const Vector& size = its.Get<Vector>(u"Size");
                FlareCorner corner;
                float nearer = 1;
                if (!of_lamp) // a little before the eye, and as large there as it is to be
                {
                    const Vector there{ at[0] + numbers.offset.x, at[1] + numbers.offset.y, 0.1f };
                    nearer = 1 / Through(eye.back, there, 3, First::Y);
                    corner.place = { nearer * Through(eye.back, there, 0, First::Y), nearer * Through(eye.back, there, 1, First::X), nearer * Through(eye.back, there, 2, First::X), 1 };
                }
                corner.size = { size.x * numbers.scale * nearer, size.y * numbers.scale * nearer, numbers.axes.x, numbers.axes.y };
                corner.distances = { numbers.from_middle, numbers.from_lamp, one.along, strength };
                corner.turned = numbers.turned;
                corner.color = numbers.color;
                if (its.Get<bool>(u"bModulateColorBySource"))
                {
                    for (size_t i = 0; i < 4; i++)
                        corner.color[i] *= source[i];
                }
                for (size_t i = 0; i < 4; i++)
                    square.corners[i] = corner, square.corners[i].on_picture = { float(i >> 1), float(i & 1) };
            }
        }
        return out;
    }

    bool FlareBox::Holds(const Vector& place) const
    {
        return std::fabs(place.x - middle.x) < half.x && std::fabs(place.y - middle.y) < half.y && std::fabs(place.z - middle.z) < half.z;
    }

    std::array<Vector, 8> FlareBox::Corners() const
    {
        std::array<Vector, 8> out;
        for (size_t i = 0; i < 8; i++)
            out[i] = { middle.x + (i & 1 ? half.x : -half.x), middle.y + (i & 2 ? half.y : -half.y), middle.z + (i & 4 ? half.z : -half.z) };
        return out;
    }

    FlareBox BoxOfFlare(ScriptMachine& m, ScriptObject& flare)
    {
        constexpr float kLarger = 1.1f;
        const Members bounds = Inside(m, flare, u"Bounds");
        const Vector& half = bounds.Get<Vector>(u"BoxExtent");
        return { bounds.Get<Vector>(u"Origin"), { half.x * kLarger + kLarger, half.y * kLarger + kLarger, half.z * kLarger + kLarger } };
    }

    float Uncovered(ScriptMachine& m, EngineState& state, float before, float counted, const FlareBox& box, const Matrix& onto_screen, float width, float height)
    {
        std::array<float, 2> least{ 10000, 10000 }, most{ -10000, -10000 };
        for (const Vector& corner : box.Corners())
        {
            if (Through(onto_screen, corner, 3, First::Y) <= 0)
                continue;
            const std::array<float, 2> at = OnScreen(onto_screen, corner), pixel{ (at[0] * 0.5f + 0.5f) * width, (0.5f - at[1] * 0.5f) * height };
            for (size_t i = 0; i < 2; i++)
                least[i] = std::min(least[i], pixel[i]), most[i] = std::max(most[i], pixel[i]);
        }
        const float part = float(WholeNumber(most[1] - least[1]) * WholeNumber(most[0] - least[0])) / (width * height);
        const float now = part == 0 ? 0 : std::clamp(counted / part, 0.0f, 1.0f);
        const float more = now - before;
        if (std::fabs(more) <= Field<float>(m, *state.engine, u"MaxTrackedOcclusionIncrement"))
            return now;
        const float step = Field<float>(m, *state.engine, u"TrackedOcclusionStepSize");
        return before + (more >= 0 ? step : -step);
    }

    void FillFlare(const CompiledShader& corners, Constants& values, const Matrix& world, const Matrix& back)
    {
        const auto put = [&](const char* name, size_t axis) {
            Vector way{ back.m[axis][0], back.m[axis][1], back.m[axis][2] };
            way.Normalize();
            const Color value{ -way.x, -way.y, -way.z, 0 };
            values.Put(corners.FindForShape(name), &value, sizeof(value));
        };
        put("CameraRight", 1), put("CameraUp", 0);
        values.Put(corners.FindForShape("LocalToWorld"), &world, sizeof(world));
    }
}
