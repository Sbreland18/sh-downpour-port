#include "weapon_breaks.h"

#include "bone_meshes.h"
#include "character_parts.h"
#include "components.h"
#include "gadgets.h"
#include "hands.h"
#include "pickups.h"
#include "poses.h"
#include "sequences.h"
#include "level_steps.h"
#include "particles.h"
#include "reach.h"
#include "scalar_math.h"
#include "solid_bodies.h"
#include "sounds.h"
#include "statistics.h"
#include "surfaces.h"

#include <algorithm>
#include <cmath>
#include <optional>

namespace Native
{
    using namespace Persons;
    using namespace Steps;
    namespace
    {
        constexpr const char16_t* kBreakup = u"SHGame.SHSkeletalMeshSocket_WeaponBreakup";

        ScriptObject& Needed(ScriptObject* one)
        {
            if (!one)
                throw ScriptError("a weapon without something that it needs to break");
            return *one;
        }
        ScriptObject& Part(ScriptMachine& m, ScriptObject& o, const char16_t* name) { return Needed(m.Use(Field<ScriptObject*>(m, o, name))); }
        // The part of an object that is a structure, with what it is called there
        template <typename T> T& Of(ScriptMachine& m, ScriptObject& o, const char16_t* part, const char16_t* name) { return Inside(m, o, part).Get<T>(name); }

        // ---- Making a weapon ----

    }

    bool IsWhole(ScriptMachine& m, ScriptObject& definition) // 82AFD088
    {
        const Members data = Inside(m, definition, u"m_Data"), models = Inside(m, definition, u"m_ModelAssets"), words = Inside(m, definition, u"m_Desc"), may = Inside(m, definition, u"m_PickupPermission");
        const auto named = [](const ScriptName& name) { return !(name == ScriptName{}); };
        return !data.Get<std::u16string>(u"m_ID").empty() && models.Get<ScriptObject*>(u"m_Mesh") && models.Get<ScriptObject*>(u"m_PhyAsset") && named(words.Get<ScriptName>(u"m_BDesc")) &&
               named(words.Get<ScriptName>(u"m_DDesc")) && words.Get<ScriptObject*>(u"m_Picture") && (may.Get<bool>(u"m_Charles") || may.Get<bool>(u"m_Denise") || may.Get<bool>(u"m_Enemies"));
    }
    bool FitsTogether(ScriptMachine& m, ScriptObject& spec) // 82AFD490
    {
        const auto both = [](ScriptObject* a, ScriptObject* b) { return !a == !b; };
        const Members basic = Inside(m, spec, u"m_10Basic"), end = Inside(m, spec, u"m_40Destruction"), later = end.Inside(u"m_BrokenVersion");
        ScriptObject* const kind = m.Use(basic.Get<ScriptObject*>(u"m_Definition"));
        if (!kind || basic.Get<float>(u"m_DurabilityCoef") < 0.0f || Of<int32_t>(m, spec, u"m_15Block", u"m_WearOut") < 0)
            return false;
        const auto positive = [&](const char16_t* part, const char16_t* name) { return Of<float>(m, spec, part, name) > 0.0f; };
        if (!positive(u"m_20Animation", u"m_AttackShift") || !positive(u"m_20Animation", u"m_AttackSpeed") || !positive(u"m_30Fire", u"m_DamageCoef") || !positive(u"m_30Melee", u"m_DamageCoef") || !positive(u"m_30Throw", u"m_DamageCoef"))
            return false;
        if (Inside(m, spec, u"m_30Fire").Inside(u"m_XAmmo").Get<int32_t>(u"m_ClipAmmo") < 1 && Inside(m, *kind, u"m_XFire").Get<bool>(u"m_Allowed"))
            return false;
        if (!both(later.Get<ScriptObject*>(u"m_Definition"), later.Get<ScriptObject*>(u"m_Specificator")))
            return false;
        for (int32_t i = 0; i < end.Get<ScriptArray>(u"m_Items").count; i++)
            if (const Members one = end.InList(u"m_Items", i); !both(one.Get<ScriptObject*>(u"m_ItemDef"), one.Get<ScriptObject*>(u"m_WeaponSpec")))
                return false;
        for (int32_t i = 0; i < end.Get<ScriptArray>(u"m_Parts").count; i++)
            if (const Members one = end.InList(u"m_Parts", i); !one.Get<ScriptObject*>(u"m_Mesh") || !one.Get<ScriptObject*>(u"m_PhyAsset"))
                return false;
        return true;
    }

    namespace
    {
        // ---- What flies off ----

        // 82A02530: where a socket is while nothing moves the bones. As it was if there is none
        Matrix AtRest(ScriptMachine& m, const EngineState& state, ScriptObject& shape, ScriptName name)
        {
            Matrix at;
            for (size_t i = 0; i < 4; i++)
                at.m[i][i] = 1.0f;
            const ScriptArray& sockets = Field<ScriptArray>(m, shape, u"Sockets");
            for (int32_t i = sockets.count; i-- > 0;)
            {
                ScriptObject& one = Needed(m.Use(At(sockets, i)));
                if (!(Field<ScriptName>(m, one, u"SocketName") == name))
                    continue;
                const int32_t bone = BoneNamed(state, &shape, Field<ScriptName>(m, one, u"BoneName"));
                if (bone == -1)
                    return at;
                const Skeleton& bones = SkeletonOf(state, &shape);
                const auto place = [&](int32_t k) { return ToMatrix(bones.rest[size_t(k)].turn, bones.rest[size_t(k)].place); };
                Matrix there = place(bone);
                for (int32_t k = bone; k != 0;)
                    k = bones.parents[size_t(k)], there = there * place(k);
                return Matrix::FromRotationAndOrigin(Field<Rotator>(m, one, u"RelativeRotation"), Field<Vector>(m, one, u"RelativeLocation")) * there;
            }
            return at;
        }

        struct Piece
        {
            Vector at, velocity;
            Rotator turned;
        };
        // 82B015C8: where something that comes out of a weapon is, so that the socket that both have fits, and how fast it is there
        std::optional<Piece> ComesOut(ScriptMachine& m, const EngineState& state, ScriptObject& weapon, const Matrix& place, ScriptObject* shape)
        {
            if (!shape)
                return {};
            const ScriptArray& sockets = Field<ScriptArray>(m, *shape, u"Sockets");
            for (int32_t i = sockets.count; i-- > 0;)
            {
                ScriptObject* const socket = m.Use(At(sockets, i));
                if (!socket || !Is(m, *socket, kBreakup) || !Field<bool>(m, *socket, u"m_Valid"))
                    continue;
                const ScriptName name = Field<ScriptName>(m, *socket, u"SocketName");
                ScriptObject& mesh = Part(m, weapon, u"m_Mesh");
                const Matrix at = AtRest(m, state, *shape, name).Inverse() * (AtRest(m, state, Part(m, mesh, u"SkeletalMesh"), name) * place);
                Piece one{ { at.m[3][0], at.m[3][1], at.m[3][2] }, {}, at.ToRotator() };
                if (ScriptObject* const moves = MovesOfSocket(m, mesh, name))
                    one.velocity = Field<Vector>(m, *moves, u"CurrLinVel");
                return one;
            }
            return {}; // the original notes both in its log
        }
        // 82B07228: as fast as it was, but away from what the weapon met
        Vector Bounces(const Vector& velocity, const Vector& way, float by)
        {
            const float fast = float(std::sqrt(MulAdd(velocity.z, velocity.z, MulAdd(velocity.x, velocity.x, velocity.y * velocity.y))) + 0x1.5798ee2308c3ap-27);
            const float part = 1.0f / fast;
            Vector r{ way.x * 2.0f + velocity.x * part, way.y * 2.0f + velocity.y * part, way.z * 2.0f + part * velocity.z };
            if (const float square = MulAdd(r.z, r.z, MulAdd(r.x, r.x, r.y * r.y)); square > 1e-8f) // 82343A08
            {
                const float to_one = float(1.0 / std::sqrt(double(square)));
                r = { r.x * to_one, r.y * to_one, r.z * to_one };
            }
            const float now = fast * by;
            return { r.x * now, r.y * now, r.z * now };
        }

        void Pushed(ScriptMachine& m, EngineState& state, ScriptObject* actor, const Vector& push) // 82AFCFF8
        {
            if (ScriptObject* const body = actor ? m.Use(Field<ScriptObject*>(m, *actor, u"CollisionComponent")) : nullptr)
                PushBody(m, state, *body, push);
        }

        ScriptObject* PawnOf(ScriptMachine& m, ScriptObject& weapon) { return As(m, m.Use(Field<ScriptObject*>(m, weapon, u"m_Owner")), u"SHGame.SHPawn"); }
        // What flies off at every place where a weapon can break apart, if somebody follows how it moves
        void FliesOff(ScriptMachine& m, EngineState& state, ScriptObject& weapon, ScriptObject* particle)
        {
            if (!particle)
                return;
            ScriptObject& mesh = Part(m, weapon, u"m_Mesh");
            const ScriptArray &sockets = Field<ScriptArray>(m, Part(m, mesh, u"SkeletalMesh"), u"Sockets"), &moves = Field<ScriptArray>(m, mesh, u"SocketsData");
            for (int32_t i = std::min(sockets.count, moves.count); i-- > 0;)
                if (ScriptObject* const one = m.Use(At(sockets, i)); one && Is(m, *one, kBreakup) && !Field<bool>(m, *one, u"m_Valid"))
                    if (ScriptObject* const now = m.Use(At(moves, i)))
                        SpawnEffect(m, state, Part(m, Needed(m.Use(WorldInfo(state))), u"MyEmitterPool"), m.Use(particle), Field<Vector>(m, *now, u"CurrPos"), ToMatrix(Field<Quaternion>(m, *now, u"CurrRot")).ToRotator());
        }

        // 82B00C40
        void BreakWeapon(ScriptMachine& m, EngineState& state, ScriptObject& weapon, const Wear& wear, Broken& left)
        {
            ScriptObject &spec = Part(m, weapon, u"m_WeaponSpec"), &mesh = Part(m, weapon, u"m_Mesh");
            if (ScriptObject* const flies = m.Use(Field<ScriptObject*>(m, mesh, u"Owner")); flies && Field<ScriptObject*>(m, mesh, u"PhysicsAssetInstance") && Field<uint8_t>(m, *flies, u"Physics") == 10) // 82BAF808
                throw NotWritten("a weapon that breaks while it falls");
            const Matrix place = Field<Matrix>(m, mesh, u"LocalToWorld");
            const Members end = Inside(m, spec, u"m_40Destruction"), effects = end.Inside(u"m_XEffects"), later = end.Inside(u"m_BrokenVersion");
            ScriptObject* const creater = m.Use(Field<ScriptObject*>(m, weapon, u"m_Creater"));
            const int32_t flags = Field<int32_t>(m, weapon, u"m_Flags");
            const auto goes_on = [&](ScriptObject& one) { // what is known about it stays known
                int32_t& own = Field<int32_t>(m, one, u"m_Flags");
                own |= 4 | (flags & 16) | (flags & 1 ? 1 : flags & 2);
            };

            for (int32_t i = 0; i < end.Get<ScriptArray>(u"m_Parts").count; i++)
            {
                const Members part = end.InList(u"m_Parts", i);
                ScriptObject* const shape = m.Use(part.Get<ScriptObject*>(u"m_Mesh"));
                const std::optional<Piece> piece = ComesOut(m, state, weapon, place, shape);
                if (!piece)
                    continue;
                PieceStart start;
                start.at = piece->at, start.turned = piece->turned, start.velocity = Bounces(piece->velocity, wear.way, 0.2f);
                ScriptObject* const flies = MakePiece(m, state);
                if (flies)
                    SetUpPiece(m, state, *flies, start, shape, m.Use(part.Get<ScriptObject*>(u"m_PhyAsset")));
                if (!flies)
                    break;
                Pushed(m, state, flies, wear.push);
            }
            for (int32_t i = 0; i < end.Get<ScriptArray>(u"m_Items").count; i++)
            {
                const Members one = end.InList(u"m_Items", i);
                ScriptObject* const definition = m.Use(one.Get<ScriptObject*>(u"m_ItemDef"));
                const std::optional<Piece> piece = ComesOut(m, state, weapon, place, m.Use(Inside(m, Needed(definition), u"m_ModelAssets").Get<ScriptObject*>(u"m_Mesh")));
                ScriptObject* const item = piece ? MakeWeapon(m, state, creater, definition, m.Use(one.Get<ScriptObject*>(u"m_WeaponSpec"))) : nullptr;
                if (!item)
                    continue;
                goes_on(*item);
                ScriptObject* const pickup = LayOut(m, state, &Needed(m.Use(Field<ScriptObject*>(m, weapon, u"m_Owner"))), *item, piece->at, piece->turned, true);
                if (!pickup)
                    continue;
                LetFall(m, state, *pickup, Bounces(piece->velocity, wear.way, 0.2f), {}, 1.0f);
                Pushed(m, state, pickup, wear.push);
                left.pickups.push_back(pickup);
            }

            FliesOff(m, state, weapon, effects.Get<ScriptObject*>(u"m_Particle"));
            ScriptObject* const owner = m.Use(Field<ScriptObject*>(m, weapon, u"m_Owner"));
            if (ScriptObject* const sound = effects.Get<ScriptObject*>(u"m_Sound"))
                PlayFor(m, state, Needed(owner), sound, Field<Vector>(m, Needed(owner), u"Location"), false, false);

            left.model = nullptr;
            left.weapon = MakeWeapon(m, state, creater, m.Use(later.Get<ScriptObject*>(u"m_Definition")), m.Use(later.Get<ScriptObject*>(u"m_Specificator")));
            if (!left.weapon)
                return;
            Field<ScriptObject*>(m, *left.weapon, u"m_Owner") = owner;
            goes_on(*left.weapon);
            left.at = { place.m[3][0], place.m[3][1], place.m[3][2] }, left.turned = place.ToRotator();
            if (ScriptObject* const shape = m.Use(later.Get<ScriptObject*>(u"m_TmpMesh")))
                left.model = &ShowThing(m, state, *shape, nullptr);
        }

        // 82C361B0, 82C3BA30: the place that the weapon came from knows what became of it.
        void TellPlace(ScriptMachine& m, ScriptObject& weapon, const Broken& left)
        {
            ScriptObject* const place = m.Use(Field<ScriptObject*>(m, weapon, u"m_Creater"));
            if (!place || (!Is(m, *place, u"SHGame.SHPickupStack_Weapon") && !Is(m, *place, u"SHGame.SHPickupFactory_Weapon")))
                return;
            std::vector<ScriptObject*> now;
            for (size_t i = left.pickups.size(); i-- > 0;)
                now.push_back(Field<ScriptObject*>(m, *left.pickups[i], u"m_Item"));
            if (left.weapon)
                now.push_back(left.weapon);
            ScriptArray& all = Field<ScriptArray>(m, *place, u"m_Spawned");
            for (int32_t i = all.count; i-- > 0;)
            {
                const Members record = InList(m, *place, u"m_Spawned", all, i);
                ScriptArray& items = record.Get<ScriptArray>(u"m_Items");
                bool there = false;
                for (int32_t k = items.count; k-- > 0;)
                    if (At(items, k) == &weapon)
                        RemoveFromArray(record.ElementOf(u"m_Items"), items, k, 1), there = true;
                if (!there)
                    continue;
                record.Get<int32_t>(u"m_Updated")++;
                const int32_t before = items.count;
                if (!now.empty())
                {
                    InsertInArray(record.ElementOf(u"m_Items"), items, before, int32_t(now.size()));
                    std::copy(now.begin(), now.end(), reinterpret_cast<ScriptObject**>(items.data) + before);
                }
                if (items.count == 0)
                    RemoveFromArray(ElementOf(m, *place, u"m_Spawned"), all, i, 1);
                return;
            }
        }
    }

    ScriptObject* MakePiece(ScriptMachine& m, EngineState& state)
    {
        return MakeActor(m, state, ClassObject(m, m.Program().Find(u"SHGame.SHSimplePhysObject")), nullptr, {}, {}, {}, nullptr, true, nullptr);
    }
    void SetUpPiece(ScriptMachine& m, EngineState& state, ScriptObject& piece, const PieceStart& start, ScriptObject* shape, ScriptObject* bodies)
    {
        ScriptObject& mesh = *m.MakeObject(m.Program().Find(u"Engine.SkeletalMeshComponent"), &piece, {}, nullptr);
        Field<ScriptObject*>(m, mesh, u"SkeletalMesh") = shape, Field<ScriptObject*>(m, mesh, u"PhysicsAsset") = bodies, Field<float>(m, mesh, u"PhysicsWeight") = 1.0f;
        m.Tell(piece, u"Setup", start, &mesh);
        DampBones(m, state, mesh, 0.3f, 0.4f); // 82AFC160
        if (start.fast > 0.0f)
        {
            HurryBones(m, state, mesh, true);
            SetTimer(m, piece, start.fast, false, m.NameFrom(u"DisableCCD"));
        }
    }

    void LitBy(ScriptMachine& m, ScriptObject& mesh, std::initializer_list<const char16_t*> channels)
    {
        const Members lit = Inside(m, mesh, u"LightingChannels");
        std::fill_n(lit.Data(), lit.Type().size, std::byte{});
        for (const char16_t* by : channels)
            *reinterpret_cast<bool*>(lit.Data() + lit.Type().by_name.at(m.NameFrom(by))->offset) = true;
    }

    ScriptObject& ShowThing(ScriptMachine& m, EngineState& state, ScriptObject& shape, ScriptObject* outer)
    {
        ScriptObject& mesh = *m.MakeObject(m.Program().Find(u"SHGame.SHAnimSkelMeshComponent"), outer ? outer : state.transient, {}, nullptr);
        Field<ScriptObject*>(m, mesh, u"SkeletalMesh") = &shape;
        Field<bool>(m, mesh, u"CastShadow") = Field<bool>(m, mesh, u"bCastDynamicShadow") = Field<bool>(m, mesh, u"bSyncActorLocationToRootRigidBody") = true;
        LitBy(m, mesh, { u"Dynamic", u"Unnamed_1", u"Flashlight" }); // 0x12000010
        for (int32_t i = MaterialCount(m, mesh); i-- > 0;)
        {
            ScriptObject& own = *m.MakeObject(m.Program().Find(u"Engine.MaterialInstanceConstant"), state.transient, {}, nullptr);
            Field<ScriptObject*>(m, own, u"Parent") = MaterialOf(m, mesh, i); // function 436, 82424E80
            PaintMesh(m, state, mesh, i, &own);
        }
        return mesh;
    }

    ScriptObject* MakeThing(ScriptMachine& m, EngineState& state, DefinitionId cls, ScriptObject* creater, ScriptObject* definition)
    {
        if (!definition || !IsWhole(m, *definition))
            return nullptr;
        ScriptObject* const made = m.MakeObject(cls, state.transient, {}, nullptr);
        if (!made)
            return nullptr;
        ScriptObject& one = *made;
        Field<ScriptObject*>(m, one, u"m_Creater") = creater, Field<ScriptObject*>(m, one, u"m_Definition") = definition, Field<ScriptObject*>(m, one, u"m_Owner") = nullptr;
        const Members models = Inside(m, *definition, u"m_ModelAssets");
        ScriptObject& bodies = Needed(m.Use(models.Get<ScriptObject*>(u"m_PhyAsset")));
        ScriptObject& mesh = ShowThing(m, state, Needed(m.Use(models.Get<ScriptObject*>(u"m_Mesh"))), &one);
        Field<ScriptObject*>(m, one, u"m_Mesh") = &mesh;
        Field<ScriptObject*>(m, mesh, u"PhysicsAsset") = &bodies, Field<float>(m, mesh, u"PhysicsWeight") = 1.0f;
        Field<bool>(m, mesh, u"BlockZeroExtent") = Field<bool>(m, mesh, u"BlockNonZeroExtent") = true;
        Field<float>(m, mesh, u"CachedMaxDrawDistance") = models.Get<float>(u"m_ZDrawDist");
        if (ScriptObject* const first = m.Use(At(Field<ScriptArray>(m, bodies, u"BodySetup"), 0)); first && state.surfaces)
            Field<uint8_t>(m, one, u"m_MaterialID") = Field<uint8_t>(m, Needed(KnownAbout(m, state, SurfaceOf(m, state, m.Use(Field<ScriptObject*>(m, *first, u"PhysMaterial"))), 0)), u"m_ID");
        else
            throw ScriptError("a weapon that is made of nothing");
        return &one;
    }

    ScriptObject* MakeWeapon(ScriptMachine& m, EngineState& state, ScriptObject* creater, ScriptObject* definition, ScriptObject* spec, const ScriptObject* cls)
    {
        if (!spec || !FitsTogether(m, *spec))
            return nullptr;
        ScriptObject* const made = MakeThing(m, state, cls ? cls->stored : m.Program().Find(u"SHGame.SHInventory_Weapon"), creater, definition);
        if (!made)
            return nullptr;
        ScriptObject& one = *made;
        if (Is(m, one, u"SHGame.SHInventory_WeaponFlashlight")) // 82B04E20: no level has one
            throw NotWritten("a lamp on a weapon");
        Field<ScriptObject*>(m, one, u"m_WeaponSpec") = spec;
        const Members basic = Inside(m, *spec, u"m_10Basic");
        Field<float>(m, one, u"m_Durability") = float(Field<int32_t>(m, Needed(m.Use(basic.Get<ScriptObject*>(u"m_Definition"))), u"m_Durability")) * basic.Get<float>(u"m_DurabilityCoef");
        Field<int32_t>(m, one, u"m_Ammo") = Inside(m, *spec, u"m_30Fire").Inside(u"m_XAmmo").Get<int32_t>(u"m_ClipAmmo");
        return &one;
    }

    ScriptObject* MakeGadget(ScriptMachine& m, EngineState& state, ScriptObject* creater, ScriptObject* definition, const ScriptObject* cls)
    {
        ScriptObject* const made = cls ? MakeThing(m, state, cls->stored, creater, definition) : nullptr;
        if (made)
            ReadyGadget(m, state, *made);
        return made;
    }

    ScriptObject* MakeMedicine(ScriptMachine& m, EngineState& state, ScriptObject* creater, ScriptObject* definition, ScriptObject* kit)
    {
        if (!kit)
            return nullptr;
        const int32_t less_harm = Field<int32_t>(m, *kit, u"m_ModDamage"); // in percent
        if ((less_harm < 1 || less_harm > 100) && Field<int32_t>(m, *kit, u"m_ModHealth") < 1)
            return nullptr;
        if (Field<ScriptObject*>(m, *kit, u"m_Effect") && !(Field<float>(m, *kit, u"m_Duration") > 0.0f))
            return nullptr;
        ScriptObject* const thing = MakeThing(m, state, m.Program().Find(u"SHGame.SHInventory_Medikit"), creater, definition);
        if (thing)
            Field<ScriptObject*>(m, *thing, u"m_MedikitDef") = kit;
        return thing;
    }

    ScriptObject* MakeCartridges(ScriptMachine& m, EngineState& state, ScriptObject* definition, ScriptObject* kind, ScriptObject* creater)
    {
        const int32_t count = kind ? Field<int32_t>(m, *kind, u"m_ShellsNum") : 0;
        if (count <= 0)
            return nullptr;
        ScriptObject* const one = MakeThing(m, state, m.Program().Find(u"SHGame.SHInventory_Ammo"), creater, definition);
        if (one)
            Field<ScriptObject*>(m, *one, u"m_AmmoDef") = kind, Field<int32_t>(m, *one, u"m_Amount") = count;
        return one;
    }

    void CountForPlayer(ScriptMachine& m, EngineState& state, ScriptObject* person, const char16_t* what)
    {
        if (person && As(m, m.Use(Field<ScriptObject*>(m, *person, u"Controller")), u"Engine.PlayerController"))
            CountOne(m, state, what);
    }

    bool WearWeapon(ScriptMachine& m, EngineState& state, ScriptObject& weapon, const Wear& wear, Broken& left)
    {
        float amount = wear.amount;
        if (!(amount > 0.0f))
            return false;
        if (ScriptObject* const game = m.Use(Field<ScriptObject*>(m, Needed(m.Use(WorldInfo(state))), u"Game")); game && Is(m, *game, u"SHGame.SHGameInfo"))
        {
            const uint8_t difficulty = GameDifficulty(m, state, *game);
            const ObjectVariable& factors = *game->type->by_name.at({ m.World().Names().Index(u"m_WeaponDurabilityMultiplier"), 0 });
            if (difficulty >= 3)
                throw ScriptError("a difficulty without a factor for how weapons wear off");
            amount = float(WholeNumber(float(std::floor(double(amount / reinterpret_cast<const float*>(game->data + factors.offset)[difficulty] + 0.5f)))));
        }
        ScriptObject& spec = Part(m, weapon, u"m_WeaponSpec");
        if (Field<int32_t>(m, Needed(m.Use(Inside(m, spec, u"m_10Basic").Get<ScriptObject*>(u"m_Definition"))), u"m_Durability") < 1)
            return false; // it lasts for ever
        float& durability = Field<float>(m, weapon, u"m_Durability");
        durability -= amount;
        ScriptObject* const owner = PawnOf(m, weapon);
        if (durability <= 0.0f && !Inside(m, spec, u"m_30Melee").Get<bool>(u"m_Stuck"))
        {
            BreakWeapon(m, state, weapon, wear, left);
            if (!left.weapon)
                CountForPlayer(m, state, owner, u"items.smashed.weapon");
            if (Field<int32_t>(m, weapon, u"m_Flags") & 16)
                TellPlace(m, weapon, left);
            return true;
        }
        if (!owner || durability > amount)
            return false;
        const Members effects = Inside(m, spec, u"m_40Destruction").Inside(u"m_XEffects");
        FliesOff(m, state, weapon, effects.Get<ScriptObject*>(u"m_WearOutParticle"));
        PlayFor(m, state, *owner, effects.Get<ScriptObject*>(u"m_WearOutSound"), Field<Vector>(m, *owner, u"Location"), false, false);
        return false;
    }

    void BreakThrown(ScriptMachine& m, EngineState& state, ScriptObject& pickup, float amount, const Vector& way, std::vector<ScriptObject*>* out)
    {
        ScriptObject* const item = m.Use(Field<ScriptObject*>(m, pickup, u"m_Item"));
        Broken left;
        if (!item || !Is(m, *item, u"SHGame.SHInventory_Weapon") || !WearWeapon(m, state, *item, { amount, way, {} }, left))
            return;
        if (state.saves && IsKeptInSaves(m, *item))
            RemoveFromSaves(m, *state.saves, &pickup, ClassObject(m, m.Program().Find(u"SHGame.SHPickupSaveData")));
        ScriptObject* const creater = m.Use(Field<ScriptObject*>(m, pickup, u"m_Creater"));
        if (left.weapon)
        {
            if (ScriptObject* const rest = LayOut(m, state, creater, *left.weapon, left.at, left.turned, true))
            {
                const Vector spin = Field<Vector>(m, pickup, u"AngularVelocity");
                LetFall(m, state, *rest, Bounces(Field<Vector>(m, pickup, u"Velocity"), way, 0.3f), { spin.x * 0.3f, spin.y * 0.3f, spin.z * 0.3f }, 2.0f);
                Pushed(m, state, rest, {});
                left.pickups.push_back(rest);
            }
        }
        else
            CountForPlayer(m, state, creater, u"items.smashed.weapon");
        if (out)
            out->insert(out->end(), left.pickups.begin(), left.pickups.end());
        RemoveActor(m, state, pickup);
    }
}
