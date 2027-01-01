#include "mesh_places.h"

#include "animation_stages.h"
#include "bone_meshes.h"
#include "components.h"
#include "poses.h"
#include "scalar_math.h"
#include "world_checks.h"

#include <cmath>
#include <cstdlib>

namespace Native
{
    namespace
    {
        constexpr uint32_t kGround = 0x209F; // what stops a person's feet and hands

        bool Is(ScriptMachine& m, ScriptObject& o, const KnownWord& cls) { return m.Program().IsA(m.Use(&o)->type->id, m.Program().Find(cls)); }
        ScriptObject* As(ScriptMachine& m, ScriptObject* o, const char16_t* cls) { return o && Is(m, *o, cls) ? o : nullptr; }
        Vector Row(const Matrix& a, size_t i) { return { a.m[i][0], a.m[i][1], a.m[i][2] }; }

        // Whether something that moves carries them
        bool Rides(ScriptMachine& m, ScriptObject& person)
        {
            for (ScriptObject* on = Field<ScriptObject*>(m, person, u"Base"); on; on = Field<ScriptObject*>(m, *on, u"Base"))
                if (!Field<bool>(m, *on, u"bStatic") && Field<bool>(m, *on, u"bMovable") && Field<bool>(m, *on, u"bIsMoving"))
                    return true;
            return false;
        }

        // 82BAE9F0: how far the whole body is pushed back, so that what they hold does not go into a wall
        Vector AwayFromWalls(ScriptMachine& m, EngineState& state, ScriptObject& mesh, float seconds)
        {
            Vector& away = Field<Vector>(m, mesh, u"ItemMeshDelta");
            const float part = seconds < 0x1.666666p-2f ? seconds * 0x1.6db6dcp+1f : 1.0f; // of a way that takes 0.35 seconds
            struct Item
            {
                const char16_t* hand;
                float length;
                bool only_aimed;
            };
            constexpr Item kItems[] = { { u"LeftHand", 23, true }, { u"LeftHand", 37, true }, { u"RightHand", 30, true }, { u"RightHand", 20, false } };
            const uint8_t type = Field<uint8_t>(m, mesh, u"AimingItemType");
            const bool aims = Field<bool>(m, mesh, u"bIsAiming");
            ScriptObject* const person = As(m, Field<ScriptObject*>(m, mesh, u"Owner"), u"SHGame.SHPawn");
            const Item* const item = person && type > 0 && type <= std::size(kItems) && (aims || !kItems[type - 1].only_aimed) ? &kItems[type - 1] : nullptr;
            ScriptObject* const player = item ? As(m, Field<ScriptObject*>(m, *person, u"Controller"), u"Engine.PlayerController") : nullptr;
            ScriptObject* const camera = player ? As(m, Field<ScriptObject*>(m, *player, u"PlayerCamera"), u"SHGame.SHPlayerCamera") : nullptr;
            if (!camera)
            {
                constexpr float kNear = 0x1.a36e2ep-14f;
                if (!(std::fabs(away.x) < kNear && std::fabs(away.y) < kNear && std::fabs(away.z) < kNear))
                    away = { away.x - part * away.x, away.y - away.y * part, away.z - away.z * part };
                return away;
            }
            // The end of what they hold, once the mesh is where the person is
            const Vector hand = Row(BoneInWorld(m, mesh, BoneNamed(state, Field<ScriptObject*>(m, mesh, u"SkeletalMesh"), m.NameFrom(item->hand))), 3);
            const Vector at = Field<Vector>(m, *person, u"Location"), mesh_at = Row(Field<Matrix>(m, mesh, u"LocalToWorld"), 3);
            const Vector way = aims ? Field<Vector>(m, *person, u"AimDirection") : Row(Matrix::FromRotationAndOrigin(Field<Rotator>(m, *person, u"Rotation"), {}), 0);
            const Vector end{ way.x * item->length + (hand.x + (at.x - mesh_at.x)), way.y * item->length + (hand.y + (at.y - mesh_at.y)), way.z * item->length + hand.z };
            // From the place next to the person on the line from the camera to there
            const Vector eye = Inside(m, *camera, u"CameraCache").Inside(u"POV").Get<Vector>(u"Location"); // function 968, 82B46738
            Vector start{ eye.x, eye.y, end.z };
            const float x = end.x - eye.x, y = end.y - eye.y, squared = MulAdd(y, y, x * x);
            if (double(squared) > 1e-8)
            {
                const float along = MulAdd(x, at.x - eye.x, MulAdd(0.0f, at.z - end.z, y * (at.y - eye.y))) / squared;
                start = { x * along + eye.x, y * along + eye.y, 0.0f * along + end.z };
            }
            const auto wall = FirstInWay(m, state, *person, start, end, { 2.5f, 2.5f, 2.5f }, kGround);
            const float left = 1.0f - (wall ? wall->time : 1.0f);
            const Vector to{ (start.x - end.x) * left, (start.y - end.y) * left, (start.z - end.z) * left };
            return away = { (to.x - away.x) * part + away.x, (to.y - away.y) * part + away.y, (to.z - away.z) * part + away.z };
        }
    }

    void PlaceMeshOfPerson(ScriptMachine& m, EngineState& state, ScriptObject& mesh, float seconds)
    {
        constexpr uint32_t kStaysOnGround = 1, kKeepsPlace = 0x20;
        const uint32_t forbids = AllForbid(m, mesh);
        ScriptObject* const person = forbids & kKeepsPlace ? nullptr : As(m, Field<ScriptObject*>(m, mesh, u"Owner"), u"SHGame.SHPawn");
        if (!person || Field<ScriptObject*>(m, *person, u"Mesh") != &mesh)
            return;
        const Vector at = Field<Vector>(m, *person, u"Location");
        Vector& before = Field<Vector>(m, mesh, u"PreviousPawnLocation");
        const Matrix in_world = Matrix::FromRotationAndOrigin(Field<Rotator>(m, *person, u"Rotation"), at);

        // Where the mesh is by its class
        ScriptObject* const usual = m.DefaultObject(m.World().Refer(person->type->id.package, person->type->id.object));
        const Vector by = Field<Vector>(m, *m.Use(Field<ScriptObject*>(m, *usual, u"Mesh")), u"Translation");
        const auto& w = in_world.m;
        Vector place{ MulAdd(w[0][0], by.x, MulAdd(w[2][0], by.z, w[1][0] * by.y)) + w[3][0], MulAdd(w[0][1], by.x, MulAdd(w[1][1], by.y, w[2][1] * by.z)) + w[3][1],
            MulAdd(w[0][2], by.x, MulAdd(w[2][2], by.z, w[1][2] * by.y)) + w[3][2] };
        const float dx = before.x - at.x, dy = before.y - at.y, dz = before.z - at.z;
        const bool jumped = MulAdd(dy, dy, MulAdd(dx, dx, dz * dz)) > 40000.0f; // 200 or more: they have been put there

        float &height = Field<float>(m, mesh, u"MeshZLocation"), &wanted = Field<float>(m, mesh, u"TargetMeshZLocation");
        if (!Field<bool>(m, mesh, u"bTickedFromOtherMeshComp") && (forbids & kStaysOnGround) && !Rides(m, *person))
        {
            // The feet go to the ground, up or down to 50, and not at once: stairs are steps for the person but not for the eye.
            constexpr float kReach = 50.0f, kFoot = 5.0f;
            const Vector start{ place.x, place.y, at.z }, end{ place.x, place.y, place.z - kReach };
            if (const auto ground = FirstInWay(m, state, *person, start, end, { kFoot, kFoot, kFoot }, kGround))
                wanted = MulAdd(end.z - start.z, ground->time, start.z) - kFoot;
            const float off = wanted - place.z;
            wanted = place.z + (off < -kReach ? -kReach : off < kReach ? off : kReach);
            float& speed = Field<float>(m, mesh, u"PawnSpeedZ");
            speed = double(seconds) > 1e-8 ? std::fabs(at.z - before.z) / seconds : 0.0f;
            float time = 0.0f;
            if (!jumped)
            {
                const float slowest = Field<float>(m, mesh, u"MeshTranslateMaxInterpTime"), quickest = Field<float>(m, mesh, u"MeshTranslateMinInterpTime");
                const float part = speed / Field<float>(m, mesh, u"MeshTranslateMaxPawnSpeedZ");
                time = MulAdd(part - 1.0f >= 0.0f ? 1.0f : part, quickest - slowest, slowest);
            }
            height = MulAdd(wanted - height, seconds < time ? seconds / time : 1.0f, height);
        }
        else
            wanted = height = place.z;
        place.z = height;

        const Vector away = AwayFromWalls(m, state, mesh, seconds);
        Vector& pushed = Field<Vector>(m, mesh, u"ExternalTranslation");
        pushed = { away.x + pushed.x, away.y + pushed.y, away.z + pushed.z };
        place = { pushed.x + place.x, place.y + pushed.y, place.z + pushed.z };
        pushed = {};

        const Matrix back = in_world.Inverse();
        const auto seen = [&](size_t i) { return MulAdd(back.m[1][i], place.y, MulAdd(back.m[0][i], place.x, back.m[2][i] * place.z)) + back.m[3][i]; };
        const Vector to{ seen(0), seen(1), seen(2) };
        if (Vector& now = Field<Vector>(m, mesh, u"Translation"); !(to == now))
            now = to, PutInPlace(m, state, mesh); // function 684
        Field<bool>(m, mesh, u"bIsTeleport") = false, Field<bool>(m, mesh, u"bMeshTraslationUpdated") = true;
        before = at;
    }
}
