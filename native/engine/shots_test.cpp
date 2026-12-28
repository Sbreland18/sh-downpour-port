// Weapons that shoot, with weapons and people made here (no game data): what is loaded, the flash, where the bullets go and what they do, and the
// shells. The comparison with the original is native/parity/script_test.cpp.

#include "things_people.h"

#include "bone_meshes.h"
#include "components.h"
#include "shots.h"
#include "solid_bodies.h"
#include "surfaces.h"
#include "weapon_breaks.h"

#include <utility>

namespace
{
    struct Shots : Things
    {
        struct PieceStart // SHGame.SHSimplePhysObject.SimplePhysObjectInitData
        {
            Vector at;
            Rotator turned;
            uint8_t channel;
            Vector velocity, spin;
            float life, moves, fast;
            bool effects;
        };
        std::vector<PieceStart> shells;
        std::vector<ScriptObject*> shaken; // how the player's controller shook

        explicit Shots(ScriptProgram& given) : Things(given)
        {
            machine.Register(u"SHGame.SHSimplePhysObject.Setup", [this](NativeCall& call) {
                shells.push_back(call.Get<PieceStart>(0));
                in(*call.self, u"CollisionComponent") = call.Get<ScriptObject*>(1);
                Inside(machine, *call.Get<ScriptObject*>(1), u"RBCollideWithChannels").Get<bool>(u"BlockingVolume") = true;
            });
            machine.Register(u"Engine.PlayerController.ClientPlayForceFeedbackWaveform", [this](NativeCall& call) { shaken.push_back(call.Get<ScriptObject*>(0)); });
        }

        // Somebody at 0, 0 with a gun at 40, 0, 60 that points along x; its muzzle is 10 further
        struct Shooter
        {
            Holder h;
            ScriptObject *gun = nullptr, *shot = nullptr, *light = nullptr, *particle = nullptr, *action = nullptr, *spec = nullptr, *kind = nullptr, *muzzle = nullptr, *about = nullptr;
            Person& p() const { return h.p(); }
        };
        auto fires(Shooter& s) { return Inside(machine, *s.spec, u"m_30Fire"); }
        auto shoots(Shooter& s) { return Inside(machine, *s.kind, u"m_XFire"); }
        auto shooter() -> Shooter
        {
            Shooter s{ holder() };
            Person& p = world_of(s.h);
            byte(*machine.DefaultObject(kind(u"SHGame.SHSimplePhysObject")), u"Role") = 3;
            shells.clear(), shaken.clear(), kinds.clear(), fresh_cache(p);
            s.gun = &found_thing(u"gun"), s.spec = in(*s.gun, u"m_WeaponSpec"), s.kind = Inside(machine, *s.spec, u"m_10Basic").Get<ScriptObject*>(u"m_Definition");
            ScriptObject &mesh = *in(*s.gun, u"m_Mesh"), &skin = *in(mesh, u"SkeletalMesh");
            s.muzzle = &socket(skin, u"Fire", u"root"), vector(*s.muzzle, u"RelativeLocation") = { 10, 0, 0 }, vector(*s.muzzle, u"RelativeScale") = { 1, 1, 1 };
            ScriptObject& out = socket(skin, u"Shell", u"root");
            vector(out, u"RelativeLocation") = { 0, 3, 2 }, vector(out, u"RelativeScale") = { 1, 1, 1 };
            ResizeArray(ElementOf(machine, mesh, u"SpaceBases"), list(mesh, u"SpaceBases"), 1), at(mesh, u"SpaceBases", 0).Get<Quaternion>(u"Rotation").w = 1, at(mesh, u"SpaceBases", 0).Get<float>(u"Scale") = 1;
            put_at(*s.gun, { 40, 0, 60 }), in(*s.gun, u"m_Owner") = p.person, count(*s.gun, u"m_Ammo") = 5, real(*s.gun, u"m_Durability") = 90;
            const Members does = shoots(s), fire = fires(s);
            does.Get<bool>(u"m_Allowed") = true, does.Get<int32_t>(u"m_ProjNum") = 1, does.Get<int32_t>(u"m_Range") = 1000, does.Get<int32_t>(u"m_HitDamage") = 30, does.Get<int32_t>(u"m_WearOut") = 2;
            count(*s.kind, u"m_Durability") = 100, fire.Get<float>(u"m_DamageCoef") = 1.5f, fire.Get<ScriptObject*>(u"m_DamageType") = kind(u"SHGame.SHDamageType");
            fire.Inside(u"m_XEffects").Get<ScriptObject*>(u"m_AttackParticle") = &make(u"Engine.ParticleSystem");
            fire.Inside(u"m_XAmmo").Get<ScriptObject*>(u"m_ShellMesh") = &make(u"Engine.SkeletalMesh"), fire.Inside(u"m_XAmmo").Get<ScriptObject*>(u"m_ShellPhyAsset") = &make(u"Engine.PhysicsAsset");
            stow(s.h, *s.gun);

            const Members hand_of = hand(s.h, 0);
            hand_of.Get<ScriptObject*>(u"m_Item") = hand_of.Get<ScriptObject*>(u"m_Weapon") = s.gun;
            s.shot = hand_of.Get<ScriptObject*>(u"m_AttackF"), s.light = in(*s.shot, u"m_Light") = &make(u"Engine.PointLightComponent"), s.particle = in(*s.shot, u"m_Particle") = &make(u"Engine.ParticleSystemComponent");
            in(*s.shot, u"m_Pawn") = p.person, in(*s.shot, u"m_FFPistol") = &make(u"Engine.Object"), in(*s.shot, u"m_FFShotgun") = &make(u"Engine.Object"), real(*s.shot, u"m_ShootingDelay") = 0.05f;
            real(*s.particle, u"Scale") = 1, vector(*s.particle, u"Scale3D") = { 1, 1, 1 };
            s.action = &make(u"SHGame.PawnActionAttackStandard"), vector(*s.action, u"m_TargetPosition") = { 500, 0, 60 };
            ScriptObject& all = *(p.state.surfaces = &make(u"SHGame.SHSemanticMaterial2Manager"));
            s.about = &make(u"SHGame.SHSemanticMaterial2Def_Standard"), Inside(machine, *s.about, u"m_Bullet").Get<int32_t>(u"m_Decal") = -1;
            put(*(in(all, u"m_DefMaterialStandard") = &make(u"SHGame.SHSemanticMaterial2_Standard")), u"m_Definitions", s.about);
            return s;
        }
        auto loads(Shooter& s, ScriptObject* weapon)
        {
            ReadyToShoot(machine, s.p().state, *s.shot, weapon);
            if (in(*s.gun, u"m_Mesh"))
                put_at(*s.gun, { 40, 0, 60 }); // nobody holds it here
        }
        auto pulls(Shooter& s) { Shoot(machine, s.p().state, *s.h.hands, *s.action); }
        auto goes_on(Shooter& s, float seconds) { GoOnWithShot(machine, s.p().state, *s.shot, seconds); }
        // Bullets from one place to another, now
        auto flies(Shooter& s, const Vector& from, const Vector& way)
        {
            vector(*s.shot, u"m_ProjOrigin") = from, vector(*s.shot, u"m_ProjDirection") = way, real(*s.shot, u"m_Time2Shooting") = 0.01f, goes_on(s, 0.02f);
        }
        auto bullet(Shooter& s, int32_t i = 0)
        {
            const ObjectVariable& all = *s.shot->type->by_name.at(machine.NameFrom(u"m_ProjData"));
            return Members(machine, *all.structure, s.shot->data + all.offset + size_t(i) * all.element_size);
        }
        auto on_gun(Shooter& s, ScriptObject* one) -> std::u16string // the point of the gun that something hangs on
        {
            ScriptObject& mesh = *in(*s.gun, u"m_Mesh");
            for (int32_t i = 0; i < list(mesh, u"Attachments").count; i++)
                if (at(mesh, u"Attachments", i).Get<ScriptObject*>(u"Component") == one)
                    return u"there";
            return u"";
        }

        void Loading()
        {
            Shooter s = shooter();
            ScriptObject &shot = *s.shot, &skin = *in(*in(*s.gun, u"m_Mesh"), u"SkeletalMesh");
            loads(s, s.gun);
            Expect(yes(shot, u"m_ValidWeapon") && in(shot, u"m_Weapon") == s.gun && count(shot, u"m_ProjNum") == 1 && real(shot, u"m_ProjMomentum") == 500 && real(shot, u"m_Time2Shooting") == -1 && yes(shot, u"m_EjectShell"), "a gun is ready");
            Expect(on_gun(s, s.light) == u"there" && on_gun(s, s.particle) == u"there" && in(*s.particle, u"Template") == fires(s).Inside(u"m_XEffects").Get<ScriptObject*>(u"m_AttackParticle"), "its flash is on it");
            yes(*s.light, u"bEnabled") = true, yes(*s.particle, u"bIsActive") = true;
            loads(s, nullptr);
            Expect(!yes(shot, u"m_ValidWeapon") && !in(shot, u"m_Weapon") && on_gun(s, s.light).empty() && on_gun(s, s.particle).empty() && !yes(*s.light, u"bEnabled") && !yes(*s.particle, u"bIsActive"), "or none");

            ScriptObject& sound = make(u"Engine.SoundCue");
            fires(s).Inside(u"m_XEffects").Get<ScriptObject*>(u"m_AttackSound") = &sound, shoots(s).Get<int32_t>(u"m_ProjNum") = 5, loads(s, s.gun);
            Expect(in(shot, u"m_Sound") == &sound && count(shot, u"m_ProjNum") == 5 && real(shot, u"m_ProjMomentum") == 100, "several bullets push less each");
            const auto throws = [&](auto& what) {
                const auto had = what;
                what = {}, loads(s, s.gun), what = had;
                const bool without = yes(shot, u"m_ValidWeapon") && !yes(shot, u"m_EjectShell");
                loads(s, s.gun);
                return without && yes(shot, u"m_EjectShell");
            };
            const Members ammo = fires(s).Inside(u"m_XAmmo");
            Expect(throws(ammo.Get<ScriptObject*>(u"m_ShellMesh")) && throws(ammo.Get<ScriptObject*>(u"m_ShellPhyAsset")) && throws(named(*slot_of(skin, u"Sockets", 1), u"SocketName")), "shells need a shape, a body and a way out");

            const auto useless = [&](auto& what) {
                const auto had = what;
                what = {}, loads(s, s.gun), what = had;
                const bool none = !yes(shot, u"m_ValidWeapon") && !in(shot, u"m_Weapon");
                loads(s, s.gun);
                return none && yes(shot, u"m_ValidWeapon");
            };
            Expect(useless(shoots(s).Get<bool>(u"m_Allowed")) && useless(named(*s.muzzle, u"SocketName")), "an axe does not shoot");
            loads(s, nullptr);
            Expect(useless(in(*s.gun, u"m_Mesh")), "nor what has no shape");
            in(shot, u"m_Light") = in(shot, u"m_Particle") = nullptr;
            Expect((loads(s, nullptr), !in(shot, u"m_Weapon")) && fails([&] { loads(s, s.gun); }, "without something"), "a gun needs its flash");
        }

        void Firing()
        {
            Shooter s = shooter();
            Person& p = s.p();
            ScriptObject &shot = *s.shot, &gun = *s.gun;
            loads(s, &gun), pulls(s);
            Expect(count(gun, u"m_Ammo") == 4 && real(gun, u"m_Durability") == 88 && yes(*s.light, u"bEnabled") && yes(*s.particle, u"bIsActive") && real(shot, u"m_LightTime") == 0.15f && real(shot, u"m_Time2Shooting") == 0.05f, "a shot goes off");
            Expect(Near(vector(shot, u"m_ProjOrigin"), { -100, 0, 60 }) && Near(vector(shot, u"m_ProjDirection"), { 1, 0, 0 }), "from behind the muzzle to its goal");
            Expect(shaken.size() == 1 && shaken[0] == in(shot, u"m_FFPistol"), "and shakes the controller");
            goes_on(s, 0.04f);
            const bool waits = yes(*s.light, u"bEnabled") && vector(shot, u"m_ProjOrigin") == bullet(s).Get<Vector>(u"m_P0") == false;
            goes_on(s, 0.02f);
            const bool flew = bullet(s).Get<Vector>(u"m_P0") == vector(shot, u"m_ProjOrigin") && Near(bullet(s).Get<Vector>(u"m_P1"), { 900, 0, 60 }, 0.01f) && Near(bullet(s).Get<Vector>(u"m_Dir"), { 1, 0, 0 }) && bullet(s).Get<int32_t>(u"m_Flags") == 0;
            const bool still = yes(*s.light, u"bEnabled");
            goes_on(s, 0.1f);
            Expect(waits && flew && still && !yes(*s.light, u"bEnabled"), "the bullet flies a little later, and the light goes out");
            bullet(s).Get<Vector>(u"m_P0") = {}, goes_on(s, 1), goes_on(s, 1);
            Expect(bullet(s).Get<Vector>(u"m_P0") == Vector{}, "once");

            // The way there
            vector(*s.action, u"m_TargetPosition") = { -100, 300, 460 }, pulls(s);
            Expect(Near(vector(shot, u"m_ProjDirection"), { 0, 0.6f, 0.8f }), "it goes where it is aimed at");
            real(*s.action, u"m_FireDispersion") = 10;
            bool spread = false, near_by = true;
            for (int i = 0; i < 30; i++)
            {
                count(gun, u"m_Ammo") = 3, pulls(s);
                const Vector way = vector(shot, u"m_ProjDirection");
                const float along = way.y * 0.6f + way.z * 0.8f;
                near_by &= along > 0.98f && along < 1.0001f, spread |= along < 0.999f;
            }
            Expect(near_by && spread, "or somewhere near"), real(*s.action, u"m_FireDispersion") = 0;
            ScriptObject& camera = *(in(*p.mind, u"PlayerCamera") = &make(u"SHGame.SHPlayerCamera"));
            vector(camera, u"Location") = { -300, 5, 90 }, pulls(s);
            const bool from_gun = Near(vector(shot, u"m_ProjOrigin"), { -100, 0, 60 });
            SetPawnState(machine, *p.person, 0, true, nullptr), count(gun, u"m_Ammo") = 5, pulls(s);
            const bool from_eyes = vector(shot, u"m_ProjOrigin") == vector(camera, u"Location");
            in(*p.mind, u"PlayerCamera") = nullptr, pulls(s);
            Expect(from_gun && from_eyes && Near(vector(shot, u"m_ProjOrigin"), { -100, 0, 60 }), "a player who aims shoots from where they look"), SetPawnState(machine, *p.person, 0, false, nullptr);

            // What is felt
            shaken.clear(), count(shot, u"m_ProjNum") = 6, pulls(s);
            const bool strong = shaken.size() == 1 && shaken[0] == in(shot, u"m_FFShotgun");
            in(*p.person, u"Controller") = nullptr, pulls(s);
            Expect(strong && shaken.size() == 1, "a shotgun shakes in its own way"), in(*p.person, u"Controller") = p.mind;

            // When nothing happens
            const auto nothing = [&] { real(shot, u"m_LightTime") = -1, pulls(s); return real(shot, u"m_LightTime") == -1; };
            count(gun, u"m_Ammo") = 0;
            const bool empty = nothing() && count(gun, u"m_Ammo") == 0;
            count(gun, u"m_Ammo") = 1, byte(*s.action, u"m_Type") = 1;
            const bool strikes = nothing() && count(gun, u"m_Ammo") == 1;
            byte(*s.action, u"m_Type") = 0;
            const Members hand_of = hand(s.h, 0);
            hand_of.Get<ScriptObject*>(u"m_Weapon") = nullptr;
            const bool bare = nothing();
            hand_of.Get<ScriptObject*>(u"m_Weapon") = &gun, hand_of.Get<ScriptObject*>(u"m_AttackF") = nullptr;
            const bool cannot = nothing();
            hand_of.Get<ScriptObject*>(u"m_AttackF") = &shot;
            Expect(empty && strikes && bare && cannot && !nothing() && count(gun, u"m_Ammo") == 0, "it needs a cartridge, a hand with a gun, and to be asked for");
            yes(shot, u"m_ValidWeapon") = false, count(gun, u"m_Ammo") = 3;
            Expect(nothing() && count(gun, u"m_Ammo") == 2, "one that is not ready only loses its cartridge");
            shoots(s).Get<bool>(u"m_Allowed") = false, pulls(s);
            Expect(count(gun, u"m_Ammo") == 2, "one that may not shoot does not"), shoots(s).Get<bool>(u"m_Allowed") = true;
            named(*s.muzzle, u"SocketName") = {}, yes(shot, u"m_ValidWeapon") = true, vector(shot, u"m_ProjOrigin") = { 1, 2, 3 }, real(shot, u"m_Time2Shooting") = -1, pulls(s);
            Expect(real(shot, u"m_Time2Shooting") == -1 && vector(shot, u"m_ProjOrigin") == Vector{ 1, 2, 3 } && real(shot, u"m_LightTime") == 0.15f, "without a muzzle no bullet comes"), named(*s.muzzle, u"SocketName") = name(u"Fire");
            Expect(fails([&] { Shoot(machine, p.state, make(u"SHGame.Hands"), *s.action); }, "a hand that"), "there has to be a hand");

            // What is heard
            ScriptObject &loud = make(u"Engine.SoundCue"), &engine = make(u"Engine.GameEngine"), &player = make(u"Engine.LocalPlayer");
            real(loud, u"MaxAudibleDistance") = 5000, p.state.engine = &engine, in(player, u"Actor") = p.mind, put(engine, u"GamePlayers", &player), in(shot, u"m_Sound") = &loud, count(gun, u"m_Ammo") = 3;
            Expect(fails([&] { pulls(s); }, "ClientHearSound"), "it is heard"), in(shot, u"m_Sound") = nullptr;

            // The last shot of an old gun
            count(gun, u"m_Ammo") = 3, real(gun, u"m_Durability") = 1, surroundings(p), pulls(s);
            Expect(hand_of.Get<ScriptObject*>(u"m_Weapon") != &gun && !in(shot, u"m_Weapon"), "a gun that breaks leaves the hand");
        }

        void Hitting()
        {
            Shooter s = shooter();
            Person& p = s.p();
            ScriptObject& shot = *s.shot;
            loads(s, s.gun);
            const Vector from{ 0, 0, 60 }, ahead{ 1, 0, 0 };
            ScriptObject& near_pot = thing(p, u"SHGame.Vase", { 150, 0, 60 }, 10, 40);
            ScriptObject& far_pot = thing(p, u"SHGame.Vase", { 250, 0, 60 }, 10, 40);
            const auto harm = [&](ScriptObject& o) { return std::exchange(count(o, u"Damage"), 0); };
            byte(near_pot, u"CollisionType") = byte(far_pot, u"CollisionType") = 2, flies(s, from, ahead);
            Expect(count(near_pot, u"Damage") == 45 && in(near_pot, u"By") == p.mind && in(near_pot, u"Causer") == p.person && in(near_pot, u"Kind") == kind(u"SHGame.SHDamageType") && Near(vector(near_pot, u"Speed"), { 500, 0, 0 }) && Near(vector(near_pot, u"Place"), { 140, 0, 60 }, 1.5f),
                   "a bullet hurts a thing");
            Expect(bullet(s).Get<int32_t>(u"m_Flags") == 1 && bullet(s).Get<Vector>(u"m_HitPos") == vector(near_pot, u"Place") && Near(bullet(s).Get<Vector>(u"m_HitNormal"), { -1, 0, 0 }), "it is written down");
            const auto hurt = [&](ScriptObject& first, ScriptObject& second) { harm(first), harm(second), flies(s, from, ahead); return std::pair{ harm(first), harm(second) }; };
            const bool wall_like = hurt(near_pot, far_pot) == std::pair{ 45, 0 };
            byte(near_pot, u"CollisionType") = 3;
            const bool weapon_like = hurt(near_pot, far_pot) == std::pair{ 45, 0 };
            byte(near_pot, u"CollisionType") = 1;
            const bool through = hurt(near_pot, far_pot) == std::pair{ 0, 45 };
            yes(near_pot, u"bProjTarget") = true;
            Expect(wall_like && weapon_like && through && hurt(near_pot, far_pot) == std::pair{ 45, 45 }, "some things stop it, some let it through, hurt or not");
            byte(near_pot, u"CollisionType") = 4, yes(near_pot, u"bProjTarget") = false, shoots(s).Get<int32_t>(u"m_Range") = 200;
            Expect(hurt(near_pot, far_pot) == std::pair{ 0, 0 } && bullet(s).Get<int32_t>(u"m_Flags") == 0, "it flies only so far");
            shoots(s).Get<int32_t>(u"m_Range") = 1000, byte(near_pot, u"CollisionType") = 2;

            // Several at once
            shoots(s).Get<int32_t>(u"m_ProjNum") = 4; // 11.25 each
            const bool each = hurt(near_pot, far_pot).first == 11 && Near(vector(near_pot, u"Speed"), { 125, 0, 0 }) && count(shot, u"m_ProjNum") == 4 && real(shot, u"m_ProjMomentum") == 125 && bullet(s, 3).Get<int32_t>(u"m_Flags") == 1 && bullet(s, 4).Get<int32_t>(u"m_Flags") == 0;
            shoots(s).Get<int32_t>(u"m_HitDamage") = 31; // 11.625 each
            Expect(each && hurt(near_pot, far_pot).first == 12, "several bullets share the harm");
            fires(s).Get<float>(u"m_Dispersion") = 20, shoots(s).Get<int32_t>(u"m_ProjNum") = 8, flies(s, from, ahead);
            Expect(!(bullet(s, 0).Get<Vector>(u"m_Dir") == bullet(s, 1).Get<Vector>(u"m_Dir")) && bullet(s, 7).Get<Vector>(u"m_Dir").x > 0.9f, "and go their own ways");
            shoots(s).Get<int32_t>(u"m_ProjNum") = 9;
            Expect(fails([&] { flies(s, from, ahead); }, "more bullets"), "up to eight");
            fires(s).Get<float>(u"m_Dispersion") = 0, shoots(s).Get<int32_t>(u"m_ProjNum") = 1, shoots(s).Get<int32_t>(u"m_HitDamage") = 30;
            fires(s).Get<ScriptObject*>(u"m_DamageType") = nullptr;
            Expect(fails([&] { flies(s, from, ahead); }, "without something"), "harm is of a kind"), fires(s).Get<ScriptObject*>(u"m_DamageType") = kind(u"SHGame.SHDamageType");

            // Somebody
            ScriptObject& victim = thing(p, u"SHGame.SHPawn", { 100, 0, 62 }, 10, 40);
            ScriptObject& skin = *(in(victim, u"Mesh") = in(victim, u"CollisionComponent"));
            yes(victim, u"CanBeInjured") = true, count(victim, u"Health") = 100;
            ScriptObject &mind = make(u"SHGame.SHAIController"), &brain = make(u"OurGameAI.Brain"), &services = make(u"OurGameAI.AIServiceLayerSimple"), &input = make(u"SHGameAI.SHAIServiceInput");
            in(victim, u"Controller") = &mind, in(mind, u"Pawn") = &victim, in(mind, u"m_BrainWrapper") = &brain, in(brain, u"m_Services") = &services;
            InsertInArray(ElementOf(machine, services, u"m_ServiceNameBackup"), list(services, u"m_ServiceNameBackup"), 0, 1), put(services, u"m_ServiceBackup", &input);
            const auto news = [&] { return list(input, u"m_OtherRequests").count; };
            const auto last = [&] { return harm_in(input, news() - 1); };
            const bool stops = hurt(near_pot, far_pot) == std::pair{ 0, 0 } && news() == 1;
            Expect(stops && bullet(s).Get<int32_t>(u"m_Flags") == 2 && last().Get<int32_t>(u"m_Damage") == 45 && last().Get<int32_t>(u"m_Reaction") == count(*machine.DefaultObject(kind(u"SHGame.SHDamageType")), u"HitReaction") && last().Get<ScriptObject*>(u"m_Instigator") == p.person && last().Get<ScriptObject*>(u"m_Component") == &skin &&
                       Near(last().Get<Vector>(u"m_Velocity"), { 500, 0, 0 }) && last().Get<uint8_t>(u"m_AttackType") == 4 && last().Get<uint8_t>(u"m_WpnCharacter") == 2,
                   "a bullet hurts somebody and stays there");
            // with bodies that stand for them
            ScriptObject &parts = *(in(victim, u"m_DmgModel") = &make(u"SHGame.SHPawnDamageModel")), &setup = make(u"Engine.RB_BodySetup");
            in(parts, u"m_SkelMesh") = &skin, vector(parts, u"m_Scale") = { 1, 1, 1 }, named(setup, u"BoneName") = name(u"Head");
            const Members geometry = Inside(machine, setup, u"AggGeom"), one = more(parts, u"m_Data"), around = Inside(machine, parts, u"m_BBox");
            InsertInArray(geometry.ElementOf(u"SphereElems"), geometry.Get<ScriptArray>(u"SphereElems"), 0, 1);
            geometry.InList(u"SphereElems", 0).Get<Matrix>(u"TM") = Matrix::FromRotationAndOrigin({}, {}), geometry.InList(u"SphereElems", 0).Get<float>(u"Radius") = 4;
            one.Get<ScriptObject*>(u"m_RBodyDef") = &setup, one.Get<bool>(u"m_Valid") = true, one.Get<Matrix>(u"m_BoneMatrix") = Matrix::FromRotationAndOrigin({}, { 100, 0, 90 });
            around.Get<Vector>(u"Min") = { 90, -10, 20 }, around.Get<Vector>(u"Max") = { 110, 10, 104 }, around.Get<uint8_t>(u"IsValid") = 1;
            const bool unused = hurt(near_pot, far_pot) == std::pair{ 0, 0 } && news() == 2;
            yes(victim, u"m_DmgModelUsedForProjectiles") = true;
            const bool past = hurt(near_pot, far_pot) == std::pair{ 45, 0 } && news() == 2;
            flies(s, { 0, 0, 90 }, ahead);
            Expect(unused && past && news() == 3 && last().Get<ScriptName>(u"m_BoneName") == name(u"Head"), "or flies past what stands for them");
        }

        // What is seen and heard there
        void Marking()
        {
            Shooter s = shooter();
            Person& p = s.p();
            loads(s, s.gun);
            const Vector from{ 0, 0, 60 }, ahead{ 1, 0, 0 };
            ScriptObject& pot = thing(p, u"SHGame.Vase", { 150, 0, 60 }, 10, 40);
            byte(pot, u"CollisionType") = 2;
            const Members means = Inside(machine, *s.about, u"m_Bullet");
            ScriptObject &dust = make(u"Engine.ParticleSystem"), &marks = *(in(*p.info, u"MyDecalManager") = &make(u"SHGame.SHDecalManager"));
            means.Get<ScriptObject*>(u"m_Particle") = &dust, makes_effects(p), flies(s, from, ahead);
            const auto seen = effects(p);
            const Rotator turned = seen.empty() ? Rotator{} : Field<Rotator>(machine, *seen[0], u"Rotation");
            Expect(seen.size() == 1 && in(*seen[0], u"Template") == &dust && Near(vector(*seen[0], u"Translation"), { 140, 0, 60 }, 1.5f) && std::abs(std::abs(turned.yaw) - 32768) < 3 && turned.pitch == 0, "something flies off towards the shooter");
            byte(pot, u"CollisionType") = 1, yes(pot, u"bProjTarget") = true, flies(s, from, ahead);
            Expect(effects(p).size() == 1, "also from what lets it through"), byte(pot, u"CollisionType") = 2;

            means.Get<int32_t>(u"m_Decal") = 1, put(marks, u"m_DecalMaterialsFire", nullptr), flies(s, from, ahead);
            means.Get<int32_t>(u"m_Decal") = 0;
            Expect(fails([&] { flies(s, from, ahead); }, "without a pattern"), "it leaves a mark"), means.Get<int32_t>(u"m_Decal") = -1;

            ScriptObject &loud = make(u"Engine.SoundCue"), &engine = make(u"Engine.GameEngine"), &player = make(u"Engine.LocalPlayer");
            real(loud, u"MaxAudibleDistance") = 5000, p.state.engine = &engine, in(player, u"Actor") = p.mind, put(engine, u"GamePlayers", &player), means.Get<ScriptObject*>(u"m_Sound") = &loud;
            Expect(fails([&] { flies(s, from, ahead); }, "ClientHearSound"), "it is heard"), means.Get<ScriptObject*>(u"m_Sound") = nullptr;

            slot_of(*in(*p.state.surfaces, u"m_DefMaterialStandard"), u"m_Definitions") = nullptr, effects(p), flies(s, from, ahead);
            Expect(effects(p).empty() && count(pot, u"Damage") == 45, "where nothing is known nothing is seen");
        }

        void Shells()
        {
            Shooter s = shooter();
            Person& p = s.p();
            loads(s, s.gun);
            const auto throws = [&] { shells.clear(), ThrowShell(machine, p.state, *s.shot); return shells.size(); };
            bool all = true, left = false, right = false, slow = false, quick = false;
            for (int i = 0; i < 40; i++)
            {
                all &= throws() == 1;
                if (shells.empty())
                    break;
                const PieceStart& one = shells[0];
                const float speed = std::sqrt(one.velocity.x * one.velocity.x + one.velocity.y * one.velocity.y + one.velocity.z * one.velocity.z);
                all &= Near(one.at, { 40, 3, 62 }) && one.channel == 6 && one.life == 30 && one.moves == 30 && one.fast == 4 && speed > 119.9f && speed < 140.1f && one.velocity.y > speed * 0.98f;
                all &= one.spin.y == 0 && std::fabs(one.spin.x) <= 20.1f && std::fabs(one.spin.z) <= 20.1f;
                left |= one.spin.x < 0, right |= one.spin.x > 0, slow |= speed < 128, quick |= speed > 132;
            }
            Expect(all && left && right && slow && quick, "a shell flies out to the side, each in its own way");
            put_at(*s.gun, { 40, 0, 60 }, { 0, 16384, 0 }), throws();
            Expect(!shells.empty() && Near(shells[0].at, { 37, 0, 62 }) && shells[0].turned.yaw == 16384 && shells[0].velocity.x < -115, "wherever the gun points");
            ScriptObject* thrown = nullptr;
            for (ScriptObject* one : p.state.levels[0].actors)
                if (one && one->type->id == program.Find(u"SHGame.SHSimplePhysObject"))
                    thrown = one;
            Expect(thrown && !Inside(machine, *in(*thrown, u"CollisionComponent"), u"RBCollideWithChannels").Get<bool>(u"BlockingVolume") && in(*in(*thrown, u"CollisionComponent"), u"SkeletalMesh") == fires(s).Inside(u"m_XAmmo").Get<ScriptObject*>(u"m_ShellMesh"), "through what only holds people back");

            yes(*s.shot, u"m_EjectShell") = false;
            const bool none = throws() == 0;
            yes(*s.shot, u"m_EjectShell") = true, in(*s.shot, u"m_Weapon") = nullptr;
            Expect(none && throws() == 0, "a gun that keeps its shells throws none");
        }

        void Run()
        {
            Loading(), Firing(), Hitting(), Marking(), Shells();
        }
    };
}

int main() { return RunTest<Shots>(); }
