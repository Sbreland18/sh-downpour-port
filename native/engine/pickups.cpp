#include "pickups.h"

#include "bone_meshes.h"
#include "character_parts.h"
#include "components.h"
#include "game_turn.h"
#include "hands.h"
#include "light_environments.h"
#include "lightning.h"
#include "player_animations.h"
#include "poses.h"
#include "scalar_math.h"
#include "sequences.h"
#include "solid_bodies.h"
#include "world_checks.h"

#include <algorithm>
#include <array>
#include <vector>

namespace Native
{
    using namespace Steps;
    namespace
    {
        constexpr const char16_t *kPickup = u"SHGame.SHPickup", *kFactory = u"SHGame.SHPickupFactory";

        ScriptObject& Needed(ScriptObject* one)
        {
            if (!one)
                throw ScriptError("a thing in the level without something that it needs");
            return *one;
        }
        ScriptObject& Part(ScriptMachine& m, ScriptObject& o, const char16_t* name) { return Needed(m.Use(Field<ScriptObject*>(m, o, name))); }
        const std::u16string& IdOf(ScriptMachine& m, ScriptObject& item) { return Inside(m, Part(m, item, u"m_Definition"), u"m_Data").Get<std::u16string>(u"m_ID"); }

        // ---- Room for a thing ----

        struct TurnedBox
        {
            Matrix place;
            Vector size; // from end to end
        };

        // 82AFC228: the boxes around the solid bodies that a mesh would have there
        std::vector<TurnedBox> BoxesAt(ScriptMachine& m, const EngineState& state, ScriptObject& mesh, const Vector& at, const Rotator& turned)
        {
            std::vector<TurnedBox> boxes;
            ScriptObject *const asset = m.Use(Field<ScriptObject*>(m, mesh, u"PhysicsAsset")), *const shape = m.Use(Field<ScriptObject*>(m, mesh, u"SkeletalMesh"));
            if (!asset)
                return boxes;
            const float all = Field<float>(m, mesh, u"Scale");
            const Vector& each = Field<Vector>(m, mesh, u"Scale3D");
            const Vector scale{ each.x * all, each.y * all, each.z * all };
            const Matrix world = Matrix::FromRotationAndOrigin(turned, at);
            const ScriptArray& setups = Field<ScriptArray>(m, *asset, u"BodySetup");
            for (int32_t i = setups.count; i-- > 0;)
            {
                ScriptObject& setup = Needed(m.Use(At(setups, i)));
                const ScriptName name = Field<ScriptName>(m, setup, u"BoneName");
                const int32_t bone = shape && !(name == ScriptName{}) ? BoneNamed(state, shape, name) : -1;
                if (bone == -1)
                    continue;
                const ScriptArray& bases = Field<ScriptArray>(m, mesh, u"SpaceBases");
                if (bone >= bases.count)
                    throw ScriptError("a mesh without a pose");
                const Members atom = InList(m, mesh, u"SpaceBases", bases, bone);
                Matrix there = ToMatrix(atom.Get<Quaternion>(u"Rotation"), atom.Get<Vector>(u"Translation"), atom.Get<float>(u"Scale")) * world;
                there.NormalizeAxes();
                const Members bodies = Inside(m, setup, u"AggGeom");
                const auto each_of = [&](const char16_t* list, const auto& size) {
                    const ScriptArray& some = bodies.Get<ScriptArray>(list);
                    for (int32_t k = 0; k < some.count; k++)
                    {
                        const Members one = bodies.InList(list, k);
                        Matrix own = one.Get<Matrix>(u"TM");
                        own.m[3][0] *= scale.x, own.m[3][1] *= scale.y, own.m[3][2] *= scale.z;
                        boxes.push_back({ own * there, size(one) });
                    }
                };
                each_of(u"BoxElems", [](const Members& one) { return Vector{ one.Get<float>(u"X"), one.Get<float>(u"Y"), one.Get<float>(u"Z") }; });
                each_of(u"SphylElems", [](const Members& one) {
                    const float wide = one.Get<float>(u"Radius") * 2.0f;
                    return Vector{ wide, wide, one.Get<float>(u"Length") + wide };
                });
                each_of(u"SphereElems", [](const Members& one) {
                    const float wide = one.Get<float>(u"Radius") * 2.0f;
                    return Vector{ wide, wide, wide };
                });
            }
            return boxes;
        }

        struct Line
        {
            Vector from, to;
        };
        // 82AF02D0: lines through a box along its longest side, one more for every 12 units that it is wide
        std::vector<Line> LinesThrough(const TurnedBox& box)
        {
            const float sizes[3] = { box.size.x, box.size.y, box.size.z };
            const size_t along = sizes[0] > sizes[1] ? (sizes[0] > sizes[2] ? 0 : 2) : (sizes[1] > sizes[2] ? 1 : 2);
            const auto axis = [&](size_t i) { return Vector{ box.place.m[i][0], box.place.m[i][1], box.place.m[i][2] }; };
            const float length = sizes[along], half = length * 0.5f;
            const Vector way = axis(along);
            Vector start{ box.place.m[3][0] - way.x * half, box.place.m[3][1] - way.y * half, box.place.m[3][2] - way.z * half };
            struct Side
            {
                int32_t count;
                Vector step;
            };
            const auto side = [&](size_t i) {
                Side r{ std::max(WholeNumber(sizes[i] * 0.0833333358168602f), 0) + 1, {} };
                if (r.count > 1)
                {
                    const Vector to = axis(i);
                    const float back = sizes[i] * 0.5f, step = sizes[i] / float(r.count);
                    r.count++;
                    start = { start.x - back * to.x, start.y - back * to.y, start.z - back * to.z };
                    r.step = { step * to.x, step * to.y, step * to.z };
                }
                return r;
            };
            const size_t next = (along + 1) % 3;
            const Side inner = side(next), outer = side((next + 1) % 3);
            std::vector<Line> lines;
            Vector row;
            for (int32_t i = 0; i < outer.count; i++, row = row + outer.step)
            {
                Vector in_row;
                for (int32_t k = 0; k < inner.count; k++, in_row = in_row + inner.step)
                {
                    const Vector from = (in_row + start) + row;
                    lines.push_back({ from, { from.x + way.x * length, from.y + way.y * length, from.z + way.z * length } });
                }
            }
            return lines;
        }

        // 82AF0828: whether a thing can be there: seen from the person, and without anything solid inside it
        bool IsFree(ScriptMachine& m, EngineState& state, ScriptObject& person, ScriptObject& mesh, const Vector& at, const Rotator& turned)
        {
            constexpr uint32_t kSolid = 0x2097;
            constexpr Vector kSmall{ 8.0f, 8.0f, 8.0f };
            const auto blocked = [&](const Vector& from, const Vector& to, const Vector& extent, uint32_t flags, bool by_nobody) { // whether a hit without an actor counts
                for (const LineHit& hit : WorldHits(m, state, &person, from, to, extent, flags))
                    if (hit.actor ? Field<bool>(m, *hit.actor, u"bBlockActors") : by_nobody)
                        return true;
                return false;
            };
            if (blocked(Field<Vector>(m, person, u"Location"), at, kSmall, kSolid, true))
                return false;
            const std::vector<TurnedBox> boxes = BoxesAt(m, state, mesh, at, turned);
            for (size_t i = boxes.size(); i-- > 0;)
                for (const Line& line : LinesThrough(boxes[i]))
                    if (blocked(line.to, line.from, {}, kTraceComplex | kSolid, false))
                        return false;
            return true;
        }

        // ---- The pickup ----

        // Where the saves know of it; their number if they do not
        int32_t PlaceInSaves(ScriptMachine& m, ScriptObject& saves, const ScriptObject* what, const ScriptObject* kind)
        {
            const ScriptArray& all = Field<ScriptArray>(m, saves, u"RegistredEntries");
            for (int32_t i = 0; i < all.count; i++)
                if (const Members one = InList(m, saves, u"RegistredEntries", all, i); one.Get<ScriptObject*>(u"Registrator") == what && one.Get<ScriptObject*>(u"Container") == kind)
                    return i;
            return all.count;
        }

        void Falls(ScriptMachine& m, EngineState& state, ScriptObject& pickup, uint8_t how, float fast_for, const Vector& velocity, const Vector& spin)
        {
            Field<bool>(m, pickup, u"m_Dynamic") = Field<bool>(m, pickup, u"m_SpawnSplash") = true;
            Field<uint8_t>(m, pickup, u"m_State") = how;
            m.Tell(pickup, u"EnablePhysics", fast_for, velocity, spin); // 82C37A10
            ScriptObject& body = Part(m, pickup, u"CollisionComponent");
            Field<bool>(m, body, u"bNotifyRigidBodyCollision") = true;
            if (how == 2)
            {
                Inside(m, body, u"RBCollideWithChannels").Get<bool>(u"Pawn") = true;
                RenewBodyKind(m, state, body); // function 552
            }
            SetTimer(m, pickup, 0.5f, true, m.NameFrom(u"CheckForRigidBodySleepState"));
        }

        // 82C360C0: nothing lies there any more, for some time or for good
        void EmptyPlace(ScriptMachine& m, EngineState& state, ScriptObject& place, ScriptObject* who)
        {
            uint8_t& now = Field<uint8_t>(m, place, u"m_State");
            now = 5;
            if (ScriptObject* const model = m.Use(Field<ScriptObject*>(m, place, u"m_Model")))
            {
                Hide(m, state, *model, true);
                if (state.touched)
                    EndGlow(m, *state.touched, &place, true);
            }
            else
                Field<ScriptObject*>(m, place, u"m_Pickup") = nullptr;
            if (const float time = Field<float>(m, place, u"m_SpawnTime"); time != 0.0f)
            {
                now = 1;
                if (time > 0.0f)
                    SetTimer(m, place, time, false, m.NameFrom(u"ReSpawnItem"));
            }
            RaiseEvents(m, state, place, u"SHGame.SeqEvent_OnUse", who, 0); // 82C11B08
        }
    }

    namespace
    {
        // 82B15820: the place of a mesh in the list of those that glow, with materials of its own; -1 if it has none for that
        int32_t PlaceOfMesh(ScriptMachine& m, EngineState& state, ScriptObject& touched, ScriptObject& mesh)
        {
            const ScriptArray& meshes = Field<ScriptArray>(m, touched, u"m_Meshes");
            int32_t which = 0;
            while (which < meshes.count && InList(m, touched, u"m_Meshes", meshes, which).Get<ScriptObject*>(u"m_Mesh") != &mesh)
                which++;
            if (which < meshes.count)
                return InList(m, touched, u"m_Meshes", meshes, which).Get<int32_t>(u"m_RefCounter")++, which;
            std::vector<ScriptObject*> materials;
            uint32_t made = 0; // which are its own from now on
            const auto shape = state.meshes.find(Is(m, mesh, u"Engine.StaticMeshComponent") ? Field<ScriptObject*>(m, mesh, u"StaticMesh") : nullptr);
            const bool stiff = Is(m, mesh, u"Engine.StaticMeshComponent"), boned = Is(m, mesh, u"Engine.SkeletalMeshComponent");
            const int32_t parts = boned ? MaterialCount(m, mesh) : stiff && shape != state.meshes.end() ? int32_t(shape->second.parts.size()) : 0; // function 512
            const auto material = [&](int32_t i) { return stiff ? PaintOf(m, state, mesh, i) : MaterialOf(m, mesh, i); };
            for (int32_t i = parts; i-- > 0;)
                if (As(m, m.Use(Field<ScriptObject*>(m, mesh, u"Outer")), u"SHGame.SHInventory")) // those that can change already
                {
                    if (ScriptObject* const one = As(m, material(i), u"Engine.MaterialInstanceConstant"))
                        materials.push_back(one);
                }
                else
                {
                    ScriptObject* const own = m.MakeObject(m.Program().Find(u"Engine.MaterialInstanceConstant"), state.transient, {}, nullptr);
                    Field<ScriptObject*>(m, *own, u"Parent") = material(i); // function 436, 82424E80
                    PaintMesh(m, state, mesh, i, own);
                    materials.push_back(own), made |= 1u << (i & 31);
                }
            if (materials.empty())
                return -1;
            InsertInArray(ElementOf(m, touched, u"m_Meshes"), Field<ScriptArray>(m, touched, u"m_Meshes"), which, 1);
            const Members one = InList(m, touched, u"m_Meshes", meshes, which);
            one.Get<ScriptObject*>(u"m_Mesh") = &mesh, one.Get<int32_t>(u"m_Mask") = int32_t(made), one.Get<int32_t>(u"m_RefCounter") = 1;
            ScriptArray& own = one.Get<ScriptArray>(u"m_Materials");
            InsertInArray(one.ElementOf(u"m_Materials"), own, 0, int32_t(materials.size()));
            std::copy(materials.begin(), materials.end(), reinterpret_cast<ScriptObject**>(own.data));
            return which;
        }
    }

    void MayGlow(ScriptMachine& m, EngineState& state, ScriptObject& touched, ScriptObject& what, std::span<ScriptObject* const> meshes)
    {
        const ScriptArray& all = Field<ScriptArray>(m, touched, u"m_Actors");
        for (int32_t i = 0; i < all.count; i++)
            if (InList(m, touched, u"m_Actors", all, i).Get<ScriptObject*>(u"m_Actor") == &what)
                return;
        std::vector<int32_t> places;
        for (size_t i = meshes.size(); i-- > 0;)
            if (const int32_t place = meshes[i] ? PlaceOfMesh(m, state, touched, *m.Use(meshes[i])) : -1; place != -1)
                places.push_back(place);
        const int32_t at = all.count;
        InsertInArray(ElementOf(m, touched, u"m_Actors"), Field<ScriptArray>(m, touched, u"m_Actors"), at, 1);
        const Members one = InList(m, touched, u"m_Actors", all, at);
        one.Get<ScriptObject*>(u"m_Actor") = &what, one.Get<ScriptObject*>(u"m_Effect") = nullptr;
        one.Get<std::u16string>(u"m_Name") = what.path.substr(what.path.rfind(u'.') + 1);
        if (!places.empty())
        {
            ScriptArray& used = one.Get<ScriptArray>(u"m_Components");
            InsertInArray(one.ElementOf(u"m_Components"), used, 0, int32_t(places.size()));
            std::copy(places.begin(), places.end(), reinterpret_cast<int32_t*>(used.data));
        }
    }
    ScriptObject& SmallLight(ScriptMachine& m, ScriptObject& actor, ScriptObject* outer, float glow)
    {
        ScriptObject& light = *m.MakeObject(m.Program().Find(u"Engine.DynamicLightEnvironmentComponent"), outer, {}, nullptr);
        Field<ScriptObject*>(m, actor, u"m_DynLightEnv") = &light;
        Field<uint8_t>(m, light, u"LightShadowMode") = 1;
        Field<float>(m, light, u"ModShadowFadeoutTime") = 0.0f, Field<float>(m, light, u"ModShadowFadeoutExponent") = 2.0f;
        Field<int32_t>(m, light, u"ShadowFadeResolution") = 64;
        Field<std::array<float, 4>>(m, light, u"AmbientGlow") = glow > 0.0f ? std::array<float, 4>{ glow, glow, glow, 1.0f } : std::array<float, 4>{};
        Field<float>(m, light, u"LightDistance") = 20.0f, Field<float>(m, light, u"ShadowDistance") = 4.0f, Field<float>(m, light, u"LightingBoundsScale") = 0.5f;
        Field<float>(m, light, u"MinShadowAngle") = 40.0f;
        Field<std::array<float, 4>>(m, light, u"MaxModulatedShadowColor") = { 0.0125f, 0.0125f, 0.0125f, 1.0f };
        Field<bool>(m, light, u"bSynthesizeSHLight") = false;
        return light;
    }

    void FindAims(ScriptMachine& m, ScriptObject& what, ScriptObject* shape)
    {
        ScriptArray& aims = Field<ScriptArray>(m, what, u"m_Targeting");
        ResizeArray(ElementOf(m, what, u"m_Targeting"), aims, 0);
        if (!shape)
            return;
        const ScriptArray& sockets = Field<ScriptArray>(m, *shape, u"Sockets");
        for (int32_t i = 0; i < sockets.count; i++)
            if (ScriptObject* const one = m.Use(At(sockets, i)); one && Is(m, *one, u"SHGame.SHSkeletalMeshSocket_Interaction") && Field<uint8_t>(m, *one, u"m_Type") == 1)
            {
                InsertInArray(ElementOf(m, what, u"m_Targeting"), aims, aims.count, 1);
                reinterpret_cast<ScriptName*>(aims.data)[aims.count - 1] = Field<ScriptName>(m, *one, u"SocketName");
            }
    }

    bool FindFreePlace(ScriptMachine& m, EngineState& state, ScriptObject& person, ScriptObject& item, Vector& at, Rotator& turned)
    {
        constexpr Vector kAround[] = { { 0, -1 }, { -0.7f, -0.7f }, { -1, 0 }, { -0.7f, 0.7f }, { 0.7f, -0.7f }, { 0, 0 }, { 1, 0 }, { 0, 1 } }; // 839C3F88
        const Matrix own = ActorToWorld(m, person);
        ScriptObject& mesh = Part(m, item, u"m_Mesh");
        const Matrix& now = Field<Matrix>(m, mesh, u"LocalToWorld");
        at = { now.m[3][0], now.m[3][1], now.m[3][2] }, turned = now.ToRotator();
        if (IsFree(m, state, person, mesh, at, turned))
            return true;
        for (size_t i = std::size(kAround); i-- > 0;)
        {
            const float ahead = kAround[i].x * 100.0f, right = kAround[i].y * 100.0f;
            const auto part = [&](size_t k) { return MulAdd(own.m[0][k], ahead, own.m[1][k] * right) + own.m[3][k]; };
            at = { part(0), part(1), part(2) };
            if (IsFree(m, state, person, mesh, at, turned))
                return false;
        }
        at = Field<Vector>(m, person, u"Location");
        return false;
    }

    bool IsKeptInSaves(ScriptMachine& m, ScriptObject& item)
    {
        const int32_t flags = Field<int32_t>(m, item, u"m_Flags");
        return (flags & 8) && ((flags & 1) || !(flags & 16));
    }

    ScriptObject* LayOut(ScriptMachine& m, EngineState& state, ScriptObject* creater, ScriptObject& item, const Vector& at, const Rotator& turned, bool anywhere, float far_away)
    {
        ScriptObject* const made = MakeActor(m, state, Persons::ClassObject(m, m.Program().Find(kPickup)), nullptr, {}, at, turned, nullptr, anywhere, nullptr);
        if (!made)
            return nullptr;
        ScriptObject& pickup = *made;
        ScriptObject &mesh = Part(m, item, u"m_Mesh"), &definition = Part(m, item, u"m_Definition");
        Field<ScriptObject*>(m, pickup, u"m_Item") = &item, Field<ScriptObject*>(m, item, u"m_Owner") = &pickup;
        Field<ScriptObject*>(m, pickup, u"m_Creater") = creater;
        Field<uint8_t>(m, pickup, u"m_State") = 0;
        Field<bool>(m, pickup, u"m_Dynamic") = true, Field<bool>(m, pickup, u"m_LevelRemoved") = false;
        Field<bool>(m, pickup, u"m_Pickable") = !Is(m, item, u"SHGame.SHInventory_Weapon") || Inside(m, Part(m, item, u"m_WeaponSpec"), u"m_10Basic").Get<bool>(u"m_Pickable");
        AttachToActor(m, state, pickup, &mesh);
        Field<float>(m, mesh, u"CachedMaxDrawDistance") = far_away > 0.0f ? far_away : Inside(m, definition, u"m_ModelAssets").Get<float>(u"m_ZDrawDist");
        Field<bool>(m, mesh, u"bSyncActorLocationToRootRigidBody") = true;
        Field<uint8_t>(m, pickup, u"CollisionType") = 2;
        Field<ScriptObject*>(m, pickup, u"CollisionComponent") = &mesh;
        ScriptObject& light = SmallLight(m, pickup, state.transient, 0.0f);
        Field<bool>(m, light, u"bDynamic") = true, Field<bool>(m, light, u"bRequiresNonLatentUpdates") = false;
        Field<float>(m, light, u"InvisibleUpdateTime") = 8.0f, Field<float>(m, light, u"MinTimeBetweenFullUpdates") = 0.2f;
        AttachToActor(m, state, pickup, &light);
        SetLightEnvironment(m, state, mesh, &light);
        SwitchLight(m, state, light, true);

        FindAims(m, pickup, m.Use(Field<ScriptObject*>(m, mesh, u"SkeletalMesh")));

        if (state.entities)
            for (const char16_t* list : { u"m_Pickups", u"m_Interactions" }) // 82B2CC40
                AppendNew(m, *state.entities, list, &pickup), Field<float>(m, *state.entities, u"m_TimeToUpdate") = 0.0f;
        if (state.touched)
            MayGlow(m, state, *state.touched, pickup, std::array{ &mesh });
        if (IsKeptInSaves(m, item))
            KeepInSaves(m, state, pickup, u"SHGame.SHPickupSaveData");
        if (state.animations)
            HoldAnimations(m, state, IdOf(m, item), 0);
        return made;
    }

    void KeepInSaves(ScriptMachine& m, EngineState& state, ScriptObject& what, const char16_t* data)
    {
        if (!state.playing || !state.saves)
            return;
        RegisterInSaves(m, *state.saves, &what, Persons::ClassObject(m, m.Program().Find(data)));
    }

    void RegisterInSaves(ScriptMachine& m, ScriptObject& saves, ScriptObject* what, ScriptObject* kind)
    {
        ScriptArray& all = Field<ScriptArray>(m, saves, u"RegistredEntries");
        if (const int32_t i = PlaceInSaves(m, saves, what, kind); i == all.count)
        {
            InsertInArray(ElementOf(m, saves, u"RegistredEntries"), all, i, 1);
            const Members entry = InList(m, saves, u"RegistredEntries", all, i);
            entry.Get<ScriptObject*>(u"Registrator") = what, entry.Get<ScriptObject*>(u"Container") = kind;
        }
    }

    // The original also looks in a list of what is saved just then
    void RemoveFromSaves(ScriptMachine& m, ScriptObject& saves, ScriptObject* what, ScriptObject* kind)
    {
        ScriptArray& all = Field<ScriptArray>(m, saves, u"RegistredEntries");
        if (const int32_t i = PlaceInSaves(m, saves, what, kind); i < all.count)
            RemoveFromArray(ElementOf(m, saves, u"RegistredEntries"), all, i, 1);
    }

    void ForgetPickup(ScriptMachine& m, EngineState& state, ScriptObject& pickup)
    {
        if (!state.playing)
            return;
        if (state.entities)
            for (const char16_t* list : { u"m_Pickups", u"m_Interactions" })
                if (RemoveQuickly(m, *state.entities, list, pickup))
                    Field<float>(m, *state.entities, u"m_TimeToUpdate") = 0.0f;
        if (state.touched)
            NeverGlow(m, state, *state.touched, pickup);
        ScriptObject& item = Part(m, pickup, u"m_Item");
        if (state.saves && IsKeptInSaves(m, item))
            RemoveFromSaves(m, *state.saves, &pickup, Persons::ClassObject(m, m.Program().Find(u"SHGame.SHPickupSaveData")));
        if (state.animations)
            LetGoOfAnimations(m, state, IdOf(m, item));
    }

    void LetFall(ScriptMachine& m, EngineState& state, ScriptObject& pickup, const Vector& velocity, const Vector& spin, float fast_for) { Falls(m, state, pickup, 1, fast_for, velocity, spin); }
    void LetFly(ScriptMachine& m, EngineState& state, ScriptObject& pickup, const Vector& velocity, const Vector& spin) { Falls(m, state, pickup, 2, 15.0f, velocity, spin); }

    void LieDown(ScriptMachine& m, EngineState& state, ScriptObject& pickup, Lying how)
    {
        const bool falls = how != Lying::Still;
        Field<bool>(m, pickup, u"m_Dynamic") = falls, Field<bool>(m, pickup, u"m_SpawnSplash") = false;
        Field<uint8_t>(m, pickup, u"m_State") = 0;
        m.Tell(pickup, u"EnablePhysics", -1.0f, Vector{}, Vector{}); // 82C37A10
        ScriptObject& body = Part(m, pickup, u"CollisionComponent");
        Field<bool>(m, body, u"bNotifyRigidBodyCollision") = how == Lying::Free; // function 464, 82790960
        if (how != Lying::Free)
            WakeBodies(m, state, body, false); // function 452, 82790700
        if (falls)
            SetTimer(m, pickup, 1.0f, true, m.NameFrom(u"CheckForRigidBodySleepState"));
    }

    void TakeFromLevel(ScriptMachine& m, EngineState& state, ScriptObject& action)
    {
        ScriptObject& use = Part(m, action, u"m_Desc");
        ScriptObject *const person = As(m, m.Use(Field<ScriptObject*>(m, use, u"m_Instigator")), u"SHGame.SHPawn"), *const target = m.Use(Field<ScriptObject*>(m, use, u"m_Target"));
        if (!target)
            throw ScriptError("something that nobody picks up");
        if (Is(m, *target, kFactory))
            return EmptyPlace(m, state, *target, person);
        if (!Is(m, *target, kPickup))
            return;
        ScriptObject &item = Part(m, *target, u"m_Item"), &mesh = Part(m, item, u"m_Mesh");
        ScriptArray& components = Field<ScriptArray>(m, *target, u"Components"); // 824ACC50
        bool there = false;
        for (int32_t i = components.count; i-- > 0;)
            if (At(components, i) == &mesh)
                RemoveFromArray(ElementOf(m, *target, u"Components"), components, i, 1), there = true;
        if (there)
            DetachComponent(m, state, mesh);
        if (Field<ScriptObject*>(m, mesh, u"PhysicsAssetInstance")) // 82AFFCE8
            GiveBoneBodies(m, state, mesh, false);
        SetLightEnvironment(m, state, mesh, nullptr);
        FollowSockets(m, state, mesh, u"SHGame.SHSkeletalMeshSocket_WeaponBreakup", false);
        if (ScriptObject* const from = As(m, m.Use(Field<ScriptObject*>(m, *target, u"m_Creater")), kFactory))
            EmptyPlace(m, state, *from, person);
        RemoveActor(m, state, *target); // 82B36D58
    }

    void EnableBodies(ScriptMachine& m, EngineState& state, ScriptObject& item, bool fast, bool free)
    {
        ScriptObject& mesh = Part(m, item, u"m_Mesh");
        if (!Field<ScriptObject*>(m, mesh, u"PhysicsAssetInstance"))
        {
            if (Field<bool>(m, mesh, u"HiddenGame"))
                Hide(m, state, mesh, false);
            GiveBoneBodies(m, state, mesh, true);
            if (!Field<ScriptObject*>(m, mesh, u"PhysicsAssetInstance"))
                return; // the original notes in its log which mesh and which bodies do not fit
            HoldBones(m, state, mesh, !free);
        }
        if (free)
            HurryBones(m, state, mesh, fast); // 82AFC0D0
    }

    void RegisterPickups(ScriptMachine& machine, EngineState& state)
    {
        machine.Register(u"SHGame.SHAnimSkelMeshComponent.EnableSocketRTimeDataByClass", [&state](NativeCall& call) { // 82B3FF10
            const ScriptObject* const cls = call.Get<ScriptObject*>(0);
            FollowSockets(call.machine, state, *call.self, cls ? call.machine.Program().Path(cls->stored).c_str() : nullptr, call.Get<bool>(1));
        });
        machine.Register(u"SHGame.SHInventory.EnablePhysAsset", [&state](NativeCall& call) { EnableBodies(call.machine, state, *call.self, call.Get<bool>(0), call.Get(1, true)); }); // 82B86758
    }
}
