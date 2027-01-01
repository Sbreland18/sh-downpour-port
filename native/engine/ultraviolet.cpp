#include "ultraviolet.h"

#include "character_parts.h"
#include "components.h"
#include "gadgets.h"
#include "level_steps.h"
#include "sequences.h"

#include "scalar_math.h"

#include <array>
#include <cmath>
#include <numbers>

namespace Native
{
    using namespace Steps;
    namespace
    {
        constexpr const char16_t *kMarks = u"UVLightActors", *kVolumes = u"UVLightMaterialVolumes";

        Vector operator-(const Vector& a, const Vector& b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }

        // What is in one of its lists. An empty place is taken by the last one, which comes again (82C4CF40).
        template <typename F> void Each(ScriptMachine& m, ScriptObject& light, const char16_t* name, const F& what)
        {
            ScriptArray& all = Field<ScriptArray>(m, light, name);
            for (int32_t i = 0; i < all.count; i++)
                if (ScriptObject* const one = m.Use(At(all, i)))
                    what(*one);
                else
                {
                    reinterpret_cast<ScriptObject**>(all.data)[i] = At(all, all.count - 1);
                    RemoveFromArray(ElementOf(m, light, name), all, all.count - 1, 1);
                    i--;
                }
        }

        // Where it points to
        Vector AheadOf(ScriptMachine& m, EngineState& state, ScriptObject& light)
        {
            ScriptObject* const lamp = As(m, Field<ScriptObject*>(m, light, u"Outer"), u"SHGame.SHInventory_GadgetFlashUV");
            if (lamp)
                return AheadOfLamp(m, state, *lamp);
            const Matrix& world = Field<Matrix>(m, light, u"LocalToWorld");
            const Vector to = Persons::Ahead(Field<Rotator>(m, light, u"Rotation"));
            const auto along = [&](size_t i) { return MulAdd(world.m[3][i], 0.0f, MulAdd(world.m[1][i], to.y, MulAdd(world.m[0][i], to.x, world.m[2][i] * to.z))); };
            return { MulAdd(world.m[3][0], 0.0f, MulAdd(to.x, world.m[0][0], MulAdd(world.m[2][0], to.z, world.m[1][0] * to.y))), along(1), along(2) };
        }

        // How far it is from `at` to the edge of something that has its middle at `middle` and is `half` as large
        float Gap(const Vector& middle, const Vector& half, const Vector& at)
        {
            const Vector way = middle - at;
            return std::sqrt(MulAdd(way.x, way.x, MulAdd(way.z, way.z, way.y * way.y))) - std::sqrt(MulAdd(half.x, half.x, MulAdd(half.z, half.z, half.y * half.y)));
        }

        // How well marks can be seen in its cone: best in the middle and from nearby
        float Visible(const Vector& at, const Vector& ahead, const Vector& marks, float gap, float most, float angle)
        {
            const float left = most - gap, half = angle * 0.5f;
            const float share = (left >= 0.0f ? left : 0.0f) / most, near = share - 1.0f >= 0.0f ? 1.0f : share;
            const float wide = (near - 0x1.ccccccp-2f) * 80.0f, narrow = (near - 0.5f) * 50.0f;
            const float one = wide + half >= 0.0f ? wide : -half, other = narrow + half >= 0.0f ? narrow : -half;
            Vector to = marks - at, way = ahead;
            to.Normalize(), way.Normalize();
            const float cone = 180.0f / ((one - other >= 0.0f ? one : other) + half);
            const float along = MulAdd(to.x, way.x, MulAdd(way.y, to.y, way.z * to.z));
            const float inside = (along >= 0.0f ? along : 0.0f) - float(Cos(double(float(std::numbers::pi / double(cone)))));
            const float some = inside >= 0.0f ? inside : 0.0f, part = some - 1.0f >= 0.0f ? 1.0f : some;
            float seen = 0.0f;
            if (part > 0.0f)
            {
                const float bent = float(Exp(double(float(Log(double(part * 0x1.e66666p-1f)))) * double(near + 1.0f)));
                const float few = bent - 1.0f >= 0.0f ? 1.0f : bent;
                seen = float(Exp(double(float(Log(double(few * 15.0f))))));
            }
            return (seen - 0.5f >= 0.0f ? 0.5f : seen) * 2.0f;
        }

        // 82C4C680
        void Shine(ScriptMachine& m, EngineState& state, ScriptObject& light)
        {
            const float &most = Field<float>(m, light, u"MaxLightDistance"), &angle = Field<float>(m, light, u"ConeAngle");
            if (most == 0.0f || (Field<ScriptArray>(m, light, kMarks).count == 0 && Field<ScriptArray>(m, light, kVolumes).count == 0))
                return;
            const Matrix& world = Field<Matrix>(m, light, u"LocalToWorld");
            const Vector at{ world.m[3][0], world.m[3][1], world.m[3][2] }, ahead = AheadOf(m, state, light);
            const auto tell = [&](ScriptObject* material) {
                if (!material)
                    return;
                SetMaterialColour(m, *material, m.NameFrom(u"UVHitLocation"), { ahead.x, ahead.y, ahead.z, angle * 0.5f });
                SetMaterialColour(m, *material, m.NameFrom(u"HitOrigin"), { at.x, at.y, at.z, most });
            };
            const auto half = [](float middle, float extent) { return ((middle + extent) - (middle - extent)) * 0.5f; };
            Each(m, light, kMarks, [&](ScriptObject& marks) {
                ScriptObject* const decal = m.Use(Field<ScriptObject*>(m, marks, u"Decal"));
                if (!decal)
                    throw ScriptError("marks for invisible light without a picture");
                const Members box = Inside(m, *decal, u"Bounds");
                const Vector &o = box.Get<Vector>(u"Origin"), &e = box.Get<Vector>(u"BoxExtent");
                const auto middle = [](float of, float extent) { return ((of - extent) + (of + extent)) * 0.5f; };
                const float gap = Gap({ middle(o.x, e.x), middle(o.y, e.y), middle(o.z, e.z) }, { half(o.x, e.x), half(o.y, e.y), half(o.z, e.z) }, at);
                if (gap > most)
                    return;
                tell(As(m, Field<ScriptObject*>(m, *decal, u"DecalMaterial"), u"Engine.MaterialInstanceConstant"));
                ShowMarks(m, marks, 1.0f);
                const Matrix place = ActorToWorld(m, marks);
                Field<float>(m, marks, u"UVLightVisibility") = Visible(at, ahead, { place.m[3][0], place.m[3][1], place.m[3][2] }, gap, most, angle); // function 892
            });
            Each(m, light, kVolumes, [&](ScriptObject& volume) {
                const auto shape = state.walls.find(Field<ScriptObject*>(m, volume, u"Brush"));
                if (shape == state.walls.end())
                    throw ScriptError("a volume without a shape");
                const Vector &o = shape->second.middle, &e = shape->second.extent;
                if (Gap(Field<Vector>(m, volume, u"Location"), { half(o.x, e.x), half(o.y, e.y), half(o.z, e.z) }, at) > most)
                    return;
                const ScriptArray& materials = Field<ScriptArray>(m, volume, u"MaterialsToModify");
                for (int32_t i = 0; i < materials.count; i++)
                    tell(As(m, At(materials, i), u"Engine.MaterialInstanceConstant"));
                if (materials.count > 0) // the original does it after each of them
                    LightMaterials(m, volume, 1.0f);
            });
        }
    }

    void ShowMarks(ScriptMachine& m, ScriptObject& marks, float strength)
    {
        Field<float>(m, marks, u"UVLightIntensity") = strength;
        ScriptObject* const decal = m.Use(Field<ScriptObject*>(m, marks, u"Decal"));
        if (!decal)
            throw ScriptError("marks for invisible light without a picture");
        if (ScriptObject* const material = As(m, Field<ScriptObject*>(m, *decal, u"DecalMaterial"), u"Engine.MaterialInstanceConstant"))
            SetMaterialNumber(m, *material, m.NameFrom(u"UVIntensity"), strength);
    }

    void LightMaterials(ScriptMachine& m, ScriptObject& volume, float strength)
    {
        const ScriptArray& all = Field<ScriptArray>(m, volume, u"MaterialsToModify");
        for (int32_t i = 0; i < all.count; i++)
            if (ScriptObject* const one = As(m, At(all, i), u"Engine.MaterialInstanceConstant")) // function 916, 82C3E5D8
                SetMaterialNumber(m, *one, m.NameFrom(u"UVIntensity"), strength);
    }

    void SwitchUltraviolet(ScriptMachine& m, EngineState& state, ScriptObject& light, bool on)
    {
        Field<bool>(m, light, u"bEnabled") = on;
        if (on)
            return Shine(m, state, light);
        Each(m, light, kMarks, [&](ScriptObject& marks) { ShowMarks(m, marks, 0.0f); });
        Each(m, light, kVolumes, [&](ScriptObject& volume) { LightMaterials(m, volume, 0.0f); });
    }

    void MoveUltraviolet(ScriptMachine& m, EngineState& state, ScriptObject& light)
    {
        ScriptObject* const game = As(m, Field<ScriptObject*>(m, *WorldInfo(state), u"Game"), u"SHGame.SHGameInfo");
        ScriptObject* const effects = game ? m.Use(Field<ScriptObject*>(m, *game, u"SHSpecialEffects")) : nullptr;
        if (!effects)
            return;
        const auto fill = [&](const char16_t* to, const char16_t* from, const char16_t* cls) {
            const ScriptArray& all = Field<ScriptArray>(m, *effects, from);
            ScriptArray& own = Field<ScriptArray>(m, light, to);
            ResizeArray(ElementOf(m, light, to), own, 0);
            for (int32_t i = 0; i < all.count; i++)
                if (ScriptObject* const one = At(all, i); !cls || (one && Is(m, *one, cls)))
                {
                    ResizeArray(ElementOf(m, light, to), own, own.count + 1);
                    reinterpret_cast<ScriptObject**>(own.data)[own.count - 1] = one;
                }
        };
        fill(kMarks, u"UVLightActors", nullptr);                                                 // function 348 of the effects
        fill(kVolumes, u"SHMaterialModifyingVolumes", u"SHGame.SHUVMaterialModifyingVolume");    // function 356
        Shine(m, state, light);
    }
}
