#include "shadow_people.h"

#include "blow_hits.h"
#include "character_parts.h"
#include "components.h"
#include "bone_meshes.h"
#include "gadgets.h"
#include "level_steps.h"
#include "sequences.h"
#include "world_checks.h"

#include <cmath>

namespace Native
{
    using namespace Steps;
    namespace
    {
        float& Visibility(ScriptMachine& m, ScriptObject& shadow) { return Field<float>(m, shadow, u"CurrentMaterialVisibility"); }

        // Function 1512, 82C289C0: it comes into sight or goes out of it, and its materials learn where the light comes from
        void ShowShadow(ScriptMachine& m, EngineState& state, ScriptObject& shadow, float seconds)
        {
            enum Light : uint8_t
            {
                kPlain = 1,
                kUltraviolet,
            };
            float& seen = Visibility(m, shadow);
            const float by = Field<float>(m, shadow, u"VisibilityFalloff");
            if (Field<bool>(m, shadow, u"VisibilityState"))
                seen = MulAdd(by, seconds, seen), seen = seen - 1.0f >= 0.0f ? 1.0f : seen;
            else
                seen = LessMul(by, seconds, seen), seen = seen >= 0.0f ? seen : 0.0f;

            // Without a lamp the original leaves parts of the direction to chance, and without a player all of this.
            std::array<float, 4> place{}, ahead{};
            ScriptObject* const player = FirstPlayer(m, state);
            if (ScriptObject* person = player ? As(m, Field<ScriptObject*>(m, *player, u"Pawn"), u"SHGame.SHPlayerPawn") : nullptr)
            {
                bool in_hand = false;
                if (ScriptObject* lamp = LampOf(m, *person, in_hand))
                {
                    ScriptObject* const mesh = m.Use(Field<ScriptObject*>(m, *lamp, u"m_Mesh"));
                    if (!mesh)
                        throw ScriptError("a lamp without a mesh shines on a shadow");
                    if (Matrix at; SocketOnMesh(m, state, *mesh, u"ConeAndLight", at)) // function 420, 82B026B8
                        place = { at.m[3][0], at.m[3][1], at.m[3][2], 0.0f };
                    const Vector way = AheadOfLamp(m, state, *lamp);
                    const uint8_t light = Field<uint8_t>(m, *lamp, u"LightState");
                    place[3] = light == kPlain ? 1.0f : 0.0f;
                    ahead = { way.x, way.y, way.z, light == kUltraviolet ? 1.0f : 0.0f };
                }
                else
                    place[3] = ahead[0] = 1.0f;
            }

            ScriptObject* const mesh = m.Use(Field<ScriptObject*>(m, shadow, u"Mesh"));
            ScriptObject* const shape = mesh ? m.Use(Field<ScriptObject*>(m, *mesh, u"SkeletalMesh")) : nullptr;
            if (!shape)
                throw ScriptError("a shadow without a body");
            for (int32_t i = 0; i < Field<ScriptArray>(m, *shape, u"Materials").count; i++)
                if (ScriptObject* material = As(m, MaterialOf(m, *mesh, i), u"Engine.MaterialInstanceConstant"))
                {
                    SetMaterialNumber(m, *material, m.NameFrom(u"codeDistortionStrength"), seen);
                    SetMaterialColour(m, *material, m.NameFrom(u"codeFlashlightPosition"), place);
                    SetMaterialColour(m, *material, m.NameFrom(u"codeFlashlightDirection"), ahead);
                }
        }
    }

    void TickShadow(ScriptMachine& m, EngineState& state, ScriptObject& shadow, float seconds)
    {
        ShowShadow(m, state, shadow, seconds); // function 1516 after it, UpdateLightingDecal, does nothing
    }

    void HurtHeart(ScriptMachine& m, EngineState& state, ScriptObject& shadow, ScriptObject& heart, const Members& harm)
    {
        constexpr uint32_t kOnComponent = 0x20C00;
        constexpr float kAround = 40.0f;
        // The place on the shadow is the same one on its heart.
        const auto onto = [](const Matrix& of, const Vector& v) {
            const auto along = [&](size_t i) { return MulAdd(v.x, of.m[0][i], MulAdd(of.m[2][i], v.z, of.m[1][i] * v.y)) + of.m[3][i]; };
            return Vector{ along(0), along(1), along(2) };
        };
        const Vector at = onto(ActorToWorld(m, heart), onto(ActorToWorld(m, shadow).Inverse(), harm.Get<Vector>(u"m_Location"))), centre = Field<Vector>(m, heart, u"Location");
        const Vector out = Persons::FlatUnit({ at.x - centre.x, at.y - centre.y, at.z - centre.z }), way{ out.x * kAround, out.y * kAround, out.z * kAround };
        const Vector from{ way.x + at.x, way.y + at.y, way.z + at.z }, to{ at.x - way.x, at.y - way.y, at.z - way.z };
        LineHit hit;
        ScriptObject* const parts = m.Use(Field<ScriptObject*>(m, heart, u"m_DmgModel"));
        ScriptObject* const mesh = parts ? nullptr : m.Use(Field<ScriptObject*>(m, heart, u"Mesh"));
        if (!parts && !mesh)
            throw ScriptError("a shadow's heart without a body");
        if (!(parts ? PartsOnLine(m, *parts, from, to, {}, hit) : ComponentLine(m, state, *mesh, from, to, {}, kOnComponent, hit)))
        {
            hit = {}, hit.location = centre, hit.normal = { 0.0f, 0.0f, -1.0f };
            if (ScriptObject* by = harm.Get<ScriptObject*>(u"m_Instigator"))
            {
                const Vector& there = Field<Vector>(m, *m.Use(by), u"Location");
                const Vector by_way{ there.x - centre.x, there.y - centre.y, there.z - centre.z };
                const float square = MulAdd(by_way.x, by_way.x, MulAdd(by_way.z, by_way.z, by_way.y * by_way.y)), one = float(1.0 / std::sqrt(double(square)));
                hit.normal = square == 1.0f ? by_way : square < 1.0e-8f ? Vector{} : Vector{ one * by_way.x, by_way.y * one, by_way.z * one };
            }
        }
        Persons::HurtPerson(m, state, heart, [&](const Members& news) {
            CopyValues(news.Type(), news.Data(), harm.Data());
            news.Get<Vector>(u"m_Location") = hit.location, news.Get<Vector>(u"m_Normal") = hit.normal, news.Get<ScriptName>(u"m_BoneName") = hit.bone;
            news.Get<ScriptObject*>(u"m_Component") = hit.component, news.Get<ScriptObject*>(u"m_Material") = hit.material, news.Get<ScriptObject*>(u"m_PhyMaterial") = hit.phys_material;
            news.Get<ScriptObject*>(u"m_DamageType") = Persons::ClassObject(m, m.Program().Find(u"SHGame.SHDamageType_NoAnimReaction"));
        });
    }

    void RegisterShadows(ScriptMachine& machine, EngineState& state)
    {
        machine.Register(u"SHGame.SHPawnShadowBase.UpdateShadowVisibility", [&state](NativeCall& call) { ShowShadow(call.machine, state, *call.self, call.Get<float>(0)); }); // 82B897D0
        machine.Register(u"SHGame.SHPawnShadowBase.UpdateLightingDecal", [](NativeCall&) {}); // 82B89868, 82A0BD40
        machine.Register(u"SHGame.SHPawnShadowBase.SetVisibilityState", [](NativeCall& call) { Field<bool>(call.machine, *call.self, u"VisibilityState") = call.Get<bool>(0); }); // 82B89888, 82C28998
        machine.Register(u"SHGame.SHPawnShadowBase.SetVisibility", [](NativeCall& call) { Visibility(call.machine, *call.self) = call.Get<float>(0); }); // 82B89928, 82C289B8
        machine.Register(u"SHGame.SHPawnShadowBase.GetVisibilityState", [](NativeCall& call) { call.Return(Field<bool>(call.machine, *call.self, u"VisibilityState")); }); // 82B899C0, 82C289A8
    }
}
