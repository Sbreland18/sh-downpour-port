#include "shots.h"

#include "aims.h"
#include "blow_hits.h"
#include "bone_meshes.h"
#include "character_parts.h"
#include "components.h"
#include "hand_attacks.h"
#include "hands.h"
#include "marks.h"
#include "particles.h"
#include "player_turn.h"
#include "sequences.h"
#include "solid_bodies.h"
#include "sounds.h"
#include "weapon_breaks.h"
#include "world_checks.h"

#include <cmath>

namespace Native
{
    using namespace Steps;
    namespace
    {
        constexpr uint32_t kBulletMeets = 0x228BF, kBulletOnMesh = 0x20800;

        ScriptObject& Needed(ScriptObject* one)
        {
            if (!one)
                throw ScriptError("a shot without something that it needs");
            return *one;
        }
        ScriptObject& Part(ScriptMachine& m, ScriptObject& o, const char16_t* name) { return Needed(m.Use(Field<ScriptObject*>(m, o, name))); }

        // What a weapon is and how it shoots
        struct Gun
        {
            ScriptObject &spec, &kind;
            Members fire, shots; // WpnSpec_Fire, Wpn_Fire
        };
        Gun GunOf(ScriptMachine& m, ScriptObject& weapon)
        {
            ScriptObject& spec = Part(m, weapon, u"m_WeaponSpec");
            ScriptObject& kind = Needed(m.Use(Inside(m, spec, u"m_10Basic").Get<ScriptObject*>(u"m_Definition")));
            return { spec, kind, Inside(m, spec, u"m_30Fire"), Inside(m, kind, u"m_XFire") };
        }

        float Chance(ScriptMachine& m, float low, float high) { return MulAdd(float(m.random.Next()) * (high - low), 0x1.0002p-15f, low); } // 82463C90
        float EitherWay(ScriptMachine& m) { return MulSub(float(m.random.Next()) * 0x1.0002p-15f, 2.0f, 1.0f); }
        Vector Times(const Vector& v, float by) { return { v.x * by, v.y * by, v.z * by }; }

        void PutOut(ScriptMachine& m, EngineState& state, ScriptObject& light)
        {
            if (bool& on = Field<bool>(m, light, u"bEnabled"); on)
                on = false, MarkComponent(m, state, light, Change::Everything);
        }

        // 82B07CB0: where bullets begin, a little behind the muzzle or where the player looks from. False if the weapon has none.
        bool Muzzle(ScriptMachine& m, const EngineState& state, ScriptObject& shot, Vector& place)
        {
            constexpr float kBehind = 150.0f;
            constexpr uint32_t kLooksAlong = 0; // of m_PawnState
            ScriptObject* const mesh = m.Use(Field<ScriptObject*>(m, Part(m, shot, u"m_Weapon"), u"m_Mesh"));
            Matrix at;
            if (!mesh || !SocketOnMesh(m, state, *mesh, u"Fire", at))
                return false;
            const Vector ahead = Persons::Ahead(at.ToRotator());
            place = { at.m[3][0] - ahead.x * kBehind, at.m[3][1] - ahead.y * kBehind, at.m[3][2] - ahead.z * kBehind };
            ScriptObject& person = Part(m, shot, u"m_Pawn");
            if (ScriptObject* const player = As(m, m.Use(Field<ScriptObject*>(m, person, u"Controller")), u"Engine.PlayerController"); player && HasPawnState(m, person, kLooksAlong))
                if (ScriptObject* const camera = As(m, m.Use(Field<ScriptObject*>(m, *player, u"PlayerCamera")), u"SHGame.SHPlayerCamera"))
                    place = Field<Vector>(m, *camera, u"Location");
            return true;
        }

        // 82B07A78: the flash, the sound and the shaking; and which way the bullets go
        void GoOff(ScriptMachine& m, EngineState& state, ScriptObject& shot, const Vector& target, float spread)
        {
            constexpr float kFlash = 0.15f;
            if (!Field<bool>(m, shot, u"m_ValidWeapon"))
                return;
            Vector &from = Field<Vector>(m, shot, u"m_ProjOrigin"), &way = Field<Vector>(m, shot, u"m_ProjDirection");
            if (Muzzle(m, state, shot, from))
                Field<float>(m, shot, u"m_Time2Shooting") = Field<float>(m, shot, u"m_ShootingDelay");
            const Vector off{ target.x - from.x, target.y - from.y, target.z - from.z };
            way = DirectionNear(m, UnitVector(off, MulAdd(off.x, off.x, MulAdd(off.y, off.y, off.z * off.z))), spread);

            Field<float>(m, shot, u"m_LightTime") = kFlash;
            ScriptObject &light = Part(m, shot, u"m_Light"), &particle = Part(m, shot, u"m_Particle"), &person = Part(m, shot, u"m_Pawn");
            if (bool& on = Field<bool>(m, light, u"bEnabled"); !on)
                on = true, MarkComponent(m, state, light, Change::Everything);
            StopEffect(m, state, particle, false);
            ActivateEffect(m, state, particle, true);
            if (ScriptObject* const sound = m.Use(Field<ScriptObject*>(m, shot, u"m_Sound"))) // halfway between the person and the muzzle
            {
                const Vector at = Field<Vector>(m, person, u"Location");
                PlayFor(m, state, person, sound, { (at.x + from.x) * 0.5f, (at.y + from.y) * 0.5f, (at.z + from.z) * 0.5f }, false, false);
            }
            if (ScriptObject* const player = As(m, m.Use(Field<ScriptObject*>(m, person, u"Controller")), u"Engine.PlayerController")) // 82B0DC40
                m.Tell(*player, u"ClientPlayForceFeedbackWaveform", Field<ScriptObject*>(m, shot, Field<int32_t>(m, shot, u"m_ProjNum") == 1 ? u"m_FFPistol" : u"m_FFShotgun"), static_cast<ScriptObject*>(nullptr));
        }

        // 82B082D0: what is seen and heard where a bullet meets something
        void BulletMark(ScriptMachine& m, EngineState& state, const LineHit& hit)
        {
            ScriptObject* const known = KnownHere(m, state, hit.phys_material ? hit.phys_material : MatterOfSurface(m, m.Use(hit.material)));
            if (!known)
                return;
            ScriptObject& world = Needed(m.Use(WorldInfo(state)));
            const Members met = Inside(m, *known, u"m_Bullet");
            if (ScriptObject* const sound = m.Use(met.Get<ScriptObject*>(u"m_Sound")))
                PlayFor(m, state, world, sound, hit.location, false, false);
            if (ScriptObject* const particle = m.Use(met.Get<ScriptObject*>(u"m_Particle")))
                SpawnEffect(m, state, Part(m, world, u"MyEmitterPool"), particle, hit.location, ToRotator(hit.normal));
            if (hit.component && Is(m, *hit.component, u"Engine.SkeletalMeshComponent"))
                return;
            LeaveMark(m, state, MarkKind::Bullet, met.Get<int32_t>(u"m_Decal"), met.Get<float>(u"m_DecalSizeMin"), met.Get<float>(u"m_DecalSizeMax"), hit);
        }

        // 82B07428: whether something that is nobody hears of a bullet, can be marked, and stops it
        struct Meets
        {
            bool hurts = false, marked = false, stops = false;
        };
        Meets MeetsThing(ScriptMachine& m, const LineHit& hit)
        {
            if (!hit.actor)
                return {};
            if (Is(m, *hit.actor, u"SHGame.SHDamageVolume"))
                return { true, false, false };
            if (Is(m, *hit.actor, u"Engine.StaticMeshCollectionActor") && hit.component && Field<bool>(m, *hit.component, u"CollideActors"))
                return { true, true, true };
            const uint8_t kind = Field<uint8_t>(m, *hit.actor, u"CollisionType");
            const bool stops = kind == 2 || kind == 3 || !hit.component, all = stops || Field<bool>(m, *hit.actor, u"bProjTarget"); // COLLIDE_BlockAll, COLLIDE_BlockWeapons
            return { all, all, stops };
        }

        // 82B07E00: the bullets fly, at once
        void FlyBullets(ScriptMachine& m, EngineState& state, ScriptObject& shot)
        {
            constexpr float kPush = 500.0f; // of all bullets together
            constexpr int32_t kHitThing = 1, kHitPerson = 2; // ProjData.m_Flags
            const Gun gun = GunOf(m, Part(m, shot, u"m_Weapon"));
            const int32_t count = gun.shots.Get<int32_t>(u"m_ProjNum"), range = gun.shots.Get<int32_t>(u"m_Range");
            const Vector from = Field<Vector>(m, shot, u"m_ProjOrigin"), way = Field<Vector>(m, shot, u"m_ProjDirection");
            ScriptObject& person = Part(m, shot, u"m_Pawn");
            Harm harm;
            harm.person = &person, harm.type = gun.fire.Get<ScriptObject*>(u"m_DamageType"), harm.motion = 1, harm.character = 2;
            harm.amount = WholeNumber(float(std::floor(double(float(gun.shots.Get<int32_t>(u"m_HitDamage")) * gun.fire.Get<float>(u"m_DamageCoef") / float(count) + 0.5f))));
            harm.reaction = Field<int32_t>(m, Needed(m.DefaultObject(&Needed(m.Use(harm.type)))), u"HitReaction");
            Field<int32_t>(m, shot, u"m_ProjNum") = count;
            const float push = Field<float>(m, shot, u"m_ProjMomentum") = kPush / float(count);

            const ObjectVariable& all = *shot.type->by_name.at(m.NameFrom(u"m_ProjData"));
            if (count > int32_t(all.count))
                throw ScriptError("more bullets than a shot has room for");
            for (int32_t i = 0; i < count; i++)
            {
                const Members bullet(m, *all.structure, shot.data + all.offset + size_t(i) * all.element_size);
                const Vector there = bullet.Get<Vector>(u"m_Dir") = DirectionNear(m, way, gun.fire.Get<float>(u"m_Dispersion"));
                bullet.Get<Vector>(u"m_P0") = from, bullet.Get<int32_t>(u"m_Flags") = 0;
                const Vector to = bullet.Get<Vector>(u"m_P1") = { there.x * float(range) + from.x, there.y * float(range) + from.y, there.z * float(range) + from.z };
                const auto strikes = [&](const LineHit& hit, bool hurts, bool marked) { // 82B081B8
                    bullet.Get<Vector>(u"m_HitPos") = hit.location, bullet.Get<Vector>(u"m_HitNormal") = hit.normal, bullet.Get<int32_t>(u"m_Flags") = kHitThing;
                    if (hurts && hit.actor)
                    {
                        harm.speed = Times(there, push);
                        HurtSomething(m, state, *hit.actor, harm, hit);
                        if (Is(m, *hit.actor, u"Engine.Pawn"))
                            bullet.Get<int32_t>(u"m_Flags") = kHitPerson;
                    }
                    if (marked)
                        BulletMark(m, state, hit);
                };
                for (const LineHit& hit : WorldHits(m, state, &person, from, to, {}, kBulletMeets))
                {
                    if (hit.actor && Is(m, *hit.actor, u"SHGame.SHPawn"))
                    {
                        LineHit part;
                        ScriptObject* const parts = Field<bool>(m, *hit.actor, u"m_DmgModelUsedForProjectiles") ? m.Use(Field<ScriptObject*>(m, *hit.actor, u"m_DmgModel")) : nullptr;
                        if (!(parts ? PartsOnLine(m, *parts, from, to, {}, part) : ComponentLine(m, state, Part(m, *hit.actor, u"Mesh"), from, to, {}, kBulletOnMesh, part)))
                            continue;
                        strikes(part, true, true);
                        break;
                    }
                    const Meets meets = MeetsThing(m, hit);
                    if (meets.hurts)
                        strikes(hit, true, meets.marked);
                    if (meets.stops)
                        break;
                }
            }
        }
    }

    void ReadyToShoot(ScriptMachine& m, EngineState& state, ScriptObject& shot, ScriptObject* weapon)
    {
        Field<bool>(m, shot, u"m_ValidWeapon") = false;
        ScriptObject*& now = Field<ScriptObject*>(m, shot, u"m_Weapon");
        if (now)
        {
            ScriptObject& mesh = Part(m, *now, u"m_Mesh");
            ScriptObject *const light = m.Use(Field<ScriptObject*>(m, shot, u"m_Light")), *const particle = m.Use(Field<ScriptObject*>(m, shot, u"m_Particle"));
            for (ScriptObject* one : { light, particle })
                if (one)
                    TakeOffMesh(m, state, mesh, *one);
            if (light)
                PutOut(m, state, *light);
            if (particle)
            {
                if (Field<bool>(m, *particle, u"bIsActive") && !Field<bool>(m, *particle, u"bWasDeactivated") && !Field<bool>(m, *particle, u"bWasCompleted"))
                    DeactivateEffect(m, state, *particle);
                StopEffect(m, state, *particle, false);
            }
            now = nullptr;
        }
        ScriptObject* const mesh = weapon ? m.Use(Field<ScriptObject*>(m, *weapon, u"m_Mesh")) : nullptr;
        if (!mesh)
            return;
        const Gun gun = GunOf(m, *weapon);
        ScriptObject* const shape = m.Use(Field<ScriptObject*>(m, *mesh, u"SkeletalMesh"));
        if (!gun.shots.Get<bool>(u"m_Allowed") || !SocketNamed(m, shape, u"Fire"))
            return;
        const int32_t count = gun.shots.Get<int32_t>(u"m_ProjNum");
        const Members ammo = gun.fire.Inside(u"m_XAmmo"), effects = gun.fire.Inside(u"m_XEffects");
        Field<bool>(m, shot, u"m_ValidWeapon") = true, now = weapon;
        Field<float>(m, shot, u"m_Time2Shooting") = -1.0f, Field<int32_t>(m, shot, u"m_ProjNum") = count, Field<float>(m, shot, u"m_ProjMomentum") = 500.0f / float(count);
        Field<bool>(m, shot, u"m_EjectShell") = SocketNamed(m, shape, u"Shell") && ammo.Get<ScriptObject*>(u"m_ShellMesh") && ammo.Get<ScriptObject*>(u"m_ShellPhyAsset");
        ScriptObject &particle = Part(m, shot, u"m_Particle"), &light = Part(m, shot, u"m_Light");
        SetEffectTemplate(m, state, particle, m.Use(effects.Get<ScriptObject*>(u"m_AttackParticle")));
        Field<ScriptObject*>(m, shot, u"m_Sound") = effects.Get<ScriptObject*>(u"m_AttackSound");
        const ScriptName at = m.NameFrom(u"Fire");
        HangOnSocket(m, state, *mesh, particle, at);
        HangOnSocket(m, state, *mesh, light, at);
    }

    void Shoot(ScriptMachine& m, EngineState& state, ScriptObject& hands, ScriptObject& action)
    {
        const ScriptArray& points = Field<ScriptArray>(m, hands, u"m_AttachPoints");
        if (points.count < 1)
            throw ScriptError("a hand that a person does not have");
        const Members hand = InList(m, hands, u"m_AttachPoints", points, 0);
        ScriptObject *const weapon = m.Use(hand.Get<ScriptObject*>(u"m_Weapon")), *const shot = m.Use(hand.Get<ScriptObject*>(u"m_AttackF"));
        if (!weapon || !shot || Field<uint8_t>(m, action, u"m_Type") != 0)
            return;
        const int32_t left = Field<int32_t>(m, *weapon, u"m_Ammo") - 1;
        if (left < 0)
            return;
        const float spread = Field<float>(m, action, u"m_FireDispersion");
        GoOff(m, state, *shot, Persons::AimOf(m, state, action), spread);
        const Gun gun = GunOf(m, *weapon);
        if (gun.shots.Get<bool>(u"m_Allowed"))
            Field<int32_t>(m, *weapon, u"m_Ammo") = left;
        if (Broken rest; WearWeapon(m, state, *weapon, { float(gun.shots.Get<int32_t>(u"m_WearOut")), {}, {} }, rest)) // 82AF3620
            ChangeWeapon(m, state, hands, 0, rest.weapon ? 1 : 2, rest.weapon, rest.model);
    }

    void GoOnWithShot(ScriptMachine& m, EngineState& state, ScriptObject& shot, float seconds)
    {
        const auto over = [&](const char16_t* name) {
            float& left = Field<float>(m, shot, name);
            return left >= 0.0f && (left -= seconds) <= 0.0f;
        };
        if (over(u"m_LightTime"))
            PutOut(m, state, Part(m, shot, u"m_Light"));
        if (over(u"m_Time2Shooting"))
            FlyBullets(m, state, shot);
    }

    void ThrowShell(ScriptMachine& m, EngineState& state, ScriptObject& shot)
    {
        ScriptObject* const weapon = m.Use(Field<ScriptObject*>(m, shot, u"m_Weapon"));
        if (!weapon || !Field<bool>(m, shot, u"m_EjectShell"))
            return;
        ScriptObject* const made = MakePiece(m, state);
        if (!made)
            return;
        PieceStart start;
        Matrix at;
        if (SocketOnMesh(m, state, Part(m, *weapon, u"m_Mesh"), u"Shell", at))
            start.at = { at.m[3][0], at.m[3][1], at.m[3][2] }, start.turned = at.ToRotator();
        const Matrix axes = Matrix::FromRotationAndOrigin(start.turned, {});
        const Vector aside{ axes.m[1][0], axes.m[1][1], axes.m[1][2] };
        const float x = EitherWay(m), z = EitherWay(m), speed = Chance(m, 120.0f, 140.0f);
        constexpr uint8_t kEffectPhysics = 6; // RBCC_EffectPhysics
        start.channel = kEffectPhysics, start.velocity = Times(DirectionNear(m, aside, 10.0f), speed);
        const float spin = Chance(m, 10.0f, 20.0f);
        start.spin = { spin * x, spin * 0.0f, spin * z }, start.life = start.moves = 30.0f, start.fast = 4.0f;
        const Members ammo = GunOf(m, *weapon).fire.Inside(u"m_XAmmo");
        SetUpPiece(m, state, *made, start, m.Use(ammo.Get<ScriptObject*>(u"m_ShellMesh")), m.Use(ammo.Get<ScriptObject*>(u"m_ShellPhyAsset")));
        ScriptObject& body = Part(m, *made, u"CollisionComponent");
        Inside(m, body, u"RBCollideWithChannels").Get<bool>(u"BlockingVolume") = false;
        RenewBodyKind(m, state, body);
    }
}
