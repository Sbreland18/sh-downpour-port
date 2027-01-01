// Heavy things that people push about, with people and things made here (no game data): SHGame.AnimStatePush and SHGame.PushableObject.

#include "solid_people.h"

#include "bone_meshes.h"
#include "player_camera.h"
#include "pushed_things.h"

#include <numbers>

namespace
{
    struct PushingTests : Solids
    {
        using Solids::Solids;

        static constexpr float kHeight = 40; // half of a person's
        static constexpr float kToRadians = std::numbers::pi_v<float> / 180;
        static constexpr int32_t kQuarter = 16384;

        // ---- What is heard on floors ----

        ScriptObject &scrapes = make(u"Engine.SoundCue"), &rolls = make(u"Engine.SoundCue"), &splashes = make(u"Engine.SoundCue"), &grates = make(u"Engine.SoundCue");
        auto known(ScriptObject& sound, ScriptObject* rolling = nullptr) -> ScriptObject&
        {
            for (ScriptObject* cue : { &sound, rolling })
                if (cue)
                    in(*cue, u"FirstNode") = &make(u"Engine.Object");
            ScriptObject &one = make(u"SHGame.SHSemanticMaterial2Def_Standard"), &surface = make(u"SHGame.SHSemanticMaterial2_Standard");
            Inside(machine, one, u"m_PushPull").Get<ScriptObject*>(u"m_HaulingSound") = &sound, Inside(machine, one, u"m_PushPull").Get<ScriptObject*>(u"m_RollingSound") = rolling;
            put(surface, u"m_Definitions", &one);
            return surface;
        }

        // ---- A thing without solid bodies ----

        auto ways(ScriptObject& object, bool turns, bool along, bool side, float speed = 1)
        {
            const Members all = Inside(machine, object, u"m_Movenment");
            all.Get<bool>(u"m_Rotation") = turns, all.Get<bool>(u"m_TranslationX") = along, all.Get<bool>(u"m_TranslationY") = side, all.Get<float>(u"m_AnimSpeed") = speed;
        }
        auto heavy(Person& p, const Vector& where) -> ScriptObject&
        {
            p.state.surfaces = &make(u"SHGame.SHSemanticMaterial2Manager"), in(*p.state.surfaces, u"m_DefMaterialStandard") = &known(scrapes, &rolls);
            ScriptObject &object = thing(p, u"SHGame.PushableObject", where, 20, 20), &sound = *(in(object, u"m_AudioComponent") = &make(u"SHGame.SHAudioComponent"));
            in(sound, u"Owner") = &object, vector(object, u"PrevLocation") = where, real(sound, u"PitchMultiplier") = 1.5f;
            return object;
        }

        struct Pushing
        {
            Actor a;
            Branch push = {}, things = {};
            ScriptObject *object = nullptr, *start = nullptr, *stop = nullptr, *camera = nullptr, *usual = nullptr, *own = nullptr, *orbit = nullptr;
            Person& p() { return *a.p; }
            ScriptObject& state() { return *a.body; }
        };
        auto pushing(bool begins = true)
        {
            Pushing s{ able(u"SHGame.AnimStatePush", u"SHGame.PawnActionPushStart") };
            Person& p = s.p();
            s.push = grow(p, *p.body, u"Push", { u"Idle", u"Push", u"Pull", u"Left", u"Right" }), s.things = grow(p, *p.arms, u"Items_ADD", { u"None" });
            const auto fast = [&](float speed) -> ScriptObject& { ScriptObject& o = animation(p, 1); real(o, u"Speed") = speed; return o; };
            real(*s.push.plays[1], u"Speed") = 30, real(*s.push.plays[4], u"Speed") = 4;
            const auto instead = [&](int32_t which, const char16_t* cls, float a, float b) {
                ScriptObject& o = node(p, cls);
                below(o, fast(a)), below(o, fast(b)), at(o, u"Children", 0).Get<float>(u"Weight") = 0.25f, at(o, u"Children", 1).Get<float>(u"Weight") = 0.75f;
                at(*s.push.node, u"Children", which).Get<ScriptObject*>(u"Anim") = &o, put(o, u"ParentNodes", s.push.node);
            };
            instead(2, u"Engine.AnimNodeBlend", 20, 40), instead(3, u"Engine.AnimNodeAdditiveBlending", 25, 80);

            ScriptObject &mind = *(p.mind = in(*p.person, u"Controller") = &make(u"SHGame.SHPlayerController")), &camera = *(s.camera = &make(u"SHGame.SHPlayerCamera"));
            in(mind, u"PlayerCamera") = &camera, in(mind, u"Pawn") = p.person, in(camera, u"PCOwner") = &mind;
            for (const auto& [mode, cls] : { std::pair{ &s.usual, u"SHGame.CameraModeMove" }, std::pair{ &s.own, u"SHGame.CameraModePushObject" }, std::pair{ &s.orbit, u"SHGame.CameraModeOrbit" } })
                *mode = &make(cls), in(**mode, u"Class") = kind(cls), in(**mode, u"Camera") = &camera, put(camera, u"CameraModes", *mode);
            in(camera, u"ActiveCameraMode") = s.usual, matrix(camera, u"PawnMatrix") = place({});

            s.object = &heavy(p, { 80, 10, 20 }), ways(*s.object, false, true, true, 2);
            s.start = &make(u"SHGame.PawnActionPushStart"), s.stop = &make(u"SHGame.PawnActionPushStop");
            ScriptObject& use = *(in(*s.start, u"m_Desc") = &make(u"SHGame.SHInteraction"));
            in(use, u"m_Target") = s.object, vector(*s.start, u"m_StartPos") = { 30, 10, 2 }, vector(*s.start, u"m_StartDir") = { 0, 1, 0 };
            yes(*s.object, u"bCollideComplex") = true, real(s.state(), u"SpeedInterpTime") = 1;
            if (begins)
                ask(p, *s.start);
            return s;
        }
        auto plays(Pushing& s, int32_t which) { return count(*s.push.node, u"ActiveChildIndex") == which; }
        auto sound(ScriptObject& object) -> ScriptObject& { return *in(object, u"m_AudioComponent"); }

        void Beginning()
        {
            {
                Pushing s = pushing();
                Person& p = s.p();
                ScriptObject &man = *p.person, &state = s.state();
                Expect(on_way(*p.body) == &state && in(state, u"Object") == s.object && Near(vector(man, u"Location"), { 30, 10, 2 + kHeight }) && yaw(p) == kQuarter && byte(man, u"Physics") == 0 && byte(state, u"OldPhysics") == 1, "somebody stands where they can push");
                Expect(!yes(*s.object, u"bCollideComplex") && !yes(state, u"bTransitionFinished") && real(state, u"AnimRate") == 1 && plays(s, 0), "and holds the thing still at first");
                Expect(real(state, u"MaxSpeedPush") == 30 && Near(real(state, u"MaxSpeedPull"), 35) && real(state, u"MaxSpeedLeft") == 25 && real(state, u"MaxSpeedRight") == 10, "how fast they go is up to the animations, but no less than 10");
                Expect(in(*s.camera, u"ActiveCameraMode") == s.own && yes(*s.camera, u"bCameraStateFrozen"), "the camera looks at that in its own way");
                const bool waits = status(*s.start) == ActionStatus::Busy;
                tick(p);
                const bool still = status(*s.start) == ActionStatus::Busy && Near(real(state, u"WaitForFullBlendTime"), 0.1f);
                tick(p, 0.11f);
                Expect(waits && still && status(*s.start) == ActionStatus::Done && real(state, u"WaitForFullBlendTime") == 0, "it has begun once the animation is seen fully");
            }
            {
                // One with a mesh is taken hold of, and let go
                Pushing s = pushing(false);
                Person& p = s.p();
                ScriptObject& mesh = *(in(*s.object, u"m_SkelMesh") = &make(u"SHGame.PushableObjectSkelComp"));
                yes(mesh, u"bHasPhysicsAssetInstance") = true;
                ask(p, *s.start);
                const bool held = real(mesh, u"PhysicsWeight") == 1;
                in(mesh, u"PhysicsAssetInstance") = &make(u"Engine.PhysicsAssetInstance"), byte(mesh, u"RBChannel") = 5;
                ask(p, *s.stop), tick(p, 1), tick(p, 1);
                Expect(held && on_way(*p.body) != &s.state() && real(mesh, u"PhysicsWeight") == 0 && byte(mesh, u"RBChannel") == 0, "what has solid bodies is taken hold of, and let go in the end");
            }
            {
                Pushing s = pushing(false);
                in(*in(*s.start, u"m_Desc"), u"m_Target") = s.p().person;
                Expect(fails([&] { ask(s.p(), *s.start); }, "pushes nothing"), "a person is nothing to push");
            }
            {
                Pushing s = pushing(false);
                in(*s.p().person, u"Controller") = nullptr;
                ask(s.p(), *s.start);
                Expect(on_way(*s.p().body) == &s.state() && in(*s.camera, u"ActiveCameraMode") == s.usual, "also without a player");
            }
        }

        void Going()
        {
            Pushing s = pushing();
            Person& p = s.p();
            ScriptObject &man = *p.person, &state = s.state(), &object = *s.object;
            Vector &stick = vector(man, u"InputMove"), &speed = vector(object, u"Velocity"), &way = vector(object, u"PhysDeltaTranslation");
            Field<Rotator>(machine, object, u"Rotation") = { 0, kQuarter, 0 };
            stick = { 1, 0, 0 };
            tick(p);
            Expect(Near(real(state, u"MoveSpeedX"), 3) && real(state, u"MoveSpeedY") == 0 && Near(way, { 0, 0.3f, 0 }) && plays(s, 0) && !yes(object, u"m_IsMoving"), "it takes time to get faster, and nothing is seen while it does not move");
            speed = { 0, 20, 0 };
            tick(p);
            Expect(Near(real(state, u"ActMoveSpeedX"), 10) && plays(s, 1) && Near(real(state, u"AnimRate"), 1 + (10.0f / 30 - 1) * 0.25f) && real(object, u"m_SpeedCoef") == real(state, u"AnimRate") && real(*s.push.plays[1], u"Rate") == real(state, u"AnimRate"), "they push as fast as it goes");
            Expect(yes(object, u"m_IsMoving") && !yes(object, u"m_IsRotating") && in(sound(object), u"SoundCue") == &scrapes && yes(sound(object), u"bWasPlaying") && count(scrapes, u"CurrentPlayCount") == 1 && real(object, u"m_MaterialCheckTime") == 0.5f, "which is heard");
            speed = { 0, -100, 0 }, stick = { -1, 0.4f, 0 };
            tick(p);
            Expect(plays(s, 2), "they pull");
            speed = { 400, 0, 0 };
            tick(p);
            Expect(plays(s, 3), "to the left");
            speed = { -900, 0, 0 };
            tick(p);
            Expect(plays(s, 4) && count(scrapes, u"CurrentPlayCount") == 1, "and to the right, with the same sound");
            speed = {};
            tick(p, 0.25f);
            Expect(plays(s, 0) && !yes(object, u"m_IsMoving") && real(object, u"m_SpeedCoef") == 0 && real(sound(object), u"FadeOutStopTime") > 0, "until it stands");
            real(state, u"ActMoveSpeedX") = 0, real(sound(object), u"FadeOutStopTime") = -1;
            tick(p);
            Expect(plays(s, 0) && real(sound(object), u"FadeOutStopTime") == -1, "and goes on standing");

            // Not every thing goes everywhere
            const auto goes = [&](bool turns, bool along, bool side, const Vector& wish, int32_t looks = 0) {
                ways(object, turns, along, side, 1), stick = wish, way = {}, real(object, u"PhysDeltaRotationAngle") = 0, Field<Rotator>(machine, object, u"Rotation") = { 0, looks, 0 }, yaw(p) = 0;
                for (const char16_t* one : { u"MoveSpeedX", u"MoveSpeedY", u"TurnSpeed", u"ActMoveSpeedX", u"ActMoveSpeedY", u"SpeedInterpTime" })
                    real(state, one) = 0;
                real(state, u"AnimRate") = 1;
                tick(p);
                return way;
            };
            Expect(Near(goes(false, true, true, { 1, 1, 0 }), { 3, 1, 0 }) && Near(goes(false, true, true, { -1, -1, 0 }), { -3.5f, -2.5f, 0 }), "anywhere");
            Expect(Near(goes(false, true, false, { 1, 1, 0 }), { 3, 0, 0 }) && Near(goes(false, false, true, { 1, 1, 0 }), { 0, 1, 0 }), "or only along or across");
            Expect(Near(goes(false, true, false, { 1, 0, 0 }, kQuarter), {}) && Near(goes(false, true, false, { 0, 1, 0 }, kQuarter), { 0, 1, 0 }), "as the thing stands, though the person's speed counts");
            Expect(Near(goes(false, false, false, { 1, 1, 0 }), {}) && Near(goes(false, true, true, { 0.5f, -0.5f, 0 }), {}), "or nowhere");
            Expect(Near(goes(false, true, true, { 1, 0, 0 }), { 3, 0, 0 }), "as fast as told");
            const auto as_told = [&](float told) { ways(object, false, true, true, told), stick = { 1, 0, 0 }, tick(p); return way.x; };
            Expect(Near(as_told(9), 15) && Near(as_told(0), 0.3f), "within limits");
            Expect(Near(goes(true, true, false, { 1, 0, 0 }), { 3, 0, 0 }) && real(object, u"PhysDeltaRotationAngle") == 0, "what can turn goes straight on");
            const Vector none = goes(true, true, false, { 1, 1, 0 });
            Expect(Near(none, {}) && real(state, u"MoveSpeedX") == 0 && Near(real(state, u"TurnSpeed"), 45) && Near(real(object, u"PhysDeltaRotationAngle"), 4.5f * kToRadians) && vector(object, u"PhysDeltaRotationAxis").z == 1 && plays(s, 4) && yes(object, u"m_IsRotating") &&
                       !yes(object, u"m_IsMoving") && real(state, u"AnimRate") == 1,
                   "or turns");
            goes(true, false, false, { 0, -1, 0 });
            Expect(Near(real(state, u"TurnSpeed"), -45) && plays(s, 3), "the other way too");
            real(state, u"TurnSpeed") = 0, real(state, u"SpeedInterpTime") = 1, stick = { 0, 1, 0 };
            tick(p);
            Expect(Near(real(state, u"TurnSpeed"), 4.5f), "it takes time to turn as well");
        }

        void Ending()
        {
            {
                Pushing s = pushing();
                Person& p = s.p();
                ScriptObject& state = s.state();
                ScriptObject& blow = make(u"SHGame.PawnActionDamage");
                Expect(ask(p, blow) == ActionStatus::Done && on_way(*p.body) == &state, "who pushes feels no blows");
                ask(p, make(u"SHGame.PawnActionMove"));
                Expect(on_way(*p.body) == &state && in(*p.body, u"m_ActiveAction") == s.start, "and does nothing else");
                real(*s.own, u"Weight") = 0.5f;
                ask(p, *s.stop);
                Expect(status(*s.start) == ActionStatus::Done && in(*p.body, u"m_ActiveAction") == s.stop && in(*s.camera, u"ActiveCameraMode") == s.orbit && yes(*s.camera, u"bCameraStateFrozen"), "they let go when they are told to");
                tick(p);
                const bool waits = on_way(*p.body) == &state && !yes(state, u"bTransitionFinished");
                real(*s.own, u"Weight") = 0;
                tick(p), tick(p);
                Expect(waits && now(p) == p.rest && status(*s.stop) == ActionStatus::Done && byte(*p.person, u"Physics") == 1 && !yes(*s.camera, u"bCameraStateFrozen") && count(*s.things.node, u"ActiveChildIndex") == 0, "and are free once the camera is back");
            }
            {
                Pushing s = pushing();
                in(*s.p().person, u"Controller") = nullptr;
                ask(s.p(), *s.stop), tick(s.p()), tick(s.p());
                Expect(now(s.p()) == s.p().rest, "at once if there is none");
            }
        }

        void Sounds()
        {
            for (ScriptObject* one : { &scrapes, &rolls })
                count(*one, u"CurrentPlayCount") = 0;
            auto kept = born();
            Person& p = *kept;
            ScriptObject &object = heavy(p, { 200, 0, 20 }), &noise = sound(object);
            const auto passes = [&](float seconds) { TickPushed(machine, p.state, object, seconds); };
            vector(object, u"Location").x = 210;
            passes(0.5f);
            Expect(Near(vector(object, u"Velocity"), { 20, 0, 0 }) && vector(object, u"PrevLocation").x == 210 && !yes(noise, u"bWasPlaying"), "a thing knows how fast it is");
            passes(0);
            Expect(vector(object, u"Velocity") == Vector{}, "though not at a moment");
            yes(object, u"m_IsMoving") = true, real(object, u"m_MaterialCheckTime") = 0.15f, real(object, u"m_SpeedCoef") = 0.45f, real(noise, u"PlaybackTime") = 3;
            passes(0.1f);
            Expect(!yes(noise, u"bWasPlaying") && real(noise, u"AdjustVolumeTargetVolume") == 0.45f && real(noise, u"AdjustVolumeStartTime") == 3 && real(noise, u"m_SrcPitchValue") == 1.5f && Near(real(noise, u"m_DstPitchValue"), 0.9f), "its sound goes with its speed");
            passes(0.1f);
            Expect(in(noise, u"SoundCue") == &scrapes && yes(noise, u"bWasPlaying") && real(object, u"m_MaterialCheckTime") == 0.5f, "and with the floor");
            for (const auto& [speed, loud, high] : { std::tuple{ 0.05f, 0.0f, 0.8f }, std::tuple{ 0.2f, 0.2f, 0.8f }, std::tuple{ 0.6f, 0.6f, 1.0f }, std::tuple{ 3.0f, 1.0f, 1.0f } })
            {
                real(object, u"m_SpeedCoef") = speed, passes(0.01f);
                Expect(real(noise, u"AdjustVolumeTargetVolume") == loud && real(noise, u"m_DstPitchValue") == high, "within limits");
            }
            const auto heard = [&] { real(object, u"m_MaterialCheckTime") = 0, passes(0.1f); return in(noise, u"SoundCue"); };
            yes(object, u"m_IsRolling") = true, yes(object, u"m_IsMoving") = false, yes(object, u"m_IsRotating") = true;
            Expect(heard() == &rolls && count(scrapes, u"CurrentPlayCount") == 0 && count(rolls, u"CurrentPlayCount") == 1, "one with wheels rolls");
            yes(object, u"m_IsRolling") = false;

            ScriptObject &plate = thing(p, u"Engine.Actor", { 210, 0, 2 }, 60, 1), &metal = make(u"Engine.PhysicalMaterial");
            yes(plate, u"bWorldGeometry") = true, in(*in(plate, u"CollisionComponent"), u"PhysMaterialOverride") = &metal;
            in(*(in(metal, u"PhysicalMaterialProperty") = &make(u"SHGame.SHPhysicalMaterialProperty")), u"m_SemanticMaterial") = &known(grates);
            Expect(heard() == &grates, "metal sounds like metal");
            vector(object, u"Location").z = 52;
            const bool near_by = heard() == &grates;
            vector(object, u"Location").z = 55;
            Expect(near_by && heard() == &scrapes, "within 50 units");
            vector(object, u"Location").z = 20;
            ScriptObject& water = thing(p, u"SHGame.SHWaterVolume", { 210, 0, 6 }, 60, 1);
            yes(water, u"bWorldGeometry") = true, in(water, u"SemanticMaterial") = &known(splashes);
            Expect(heard() == &splashes, "and water like water");
            in(water, u"SemanticMaterial") = nullptr;
            Expect(heard() == &scrapes, "if it is known what kind that is");
            vector(object, u"Location").z = 500;
            Expect(heard() == &scrapes, "nothing below sounds as usual");

            ScriptObject& lists = *(p.state.entities = &make(u"SHGame.Lists"));
            put(lists, u"m_Interactions", &object), passes(0.1f);
            const bool stays = list(lists, u"m_Interactions").count == 1;
            yes(object, u"m_WasDisabled") = true, passes(0.1f);
            Expect(stays && !list(lists, u"m_Interactions").count && !yes(object, u"m_WasDisabled"), "one that is switched off is nothing to use any more");

            HushPushing(machine, p.state, object);
            const bool fades = real(noise, u"FadeOutStopTime") > 0 && !yes(object, u"m_IsRotating");
            yes(noise, u"bFinished") = true, real(noise, u"FadeOutStopTime") = -1, HushPushing(machine, p.state, object);
            Expect(fades && real(noise, u"FadeOutStopTime") == -1, "what is over does not fade");
            p.state.playing = false, yes(object, u"m_InitEntryPoints") = true;
            passes(0.1f);
            Expect(!yes(object, u"m_InitEntryPoints") && list(object, u"m_EntryPoints").count == 0, "without a mesh nobody can take hold of it");
            ScriptObject &mesh = *(in(object, u"m_SkelMesh") = &make(u"SHGame.PushableObjectSkelComp")), &shape = *(in(mesh, u"SkeletalMesh") = &make(u"Engine.SkeletalMesh"));
            FindHolds(machine, p.state, object);
            Expect(list(object, u"m_EntryPoints").count == 0, "nor without places for hands");
            ScriptObject &left = make(u"SHGame.SHSkeletalMeshSocket_Interaction"), &right = make(u"SHGame.SHSkeletalMeshSocket_Interaction"), &ends = make(u"SHGame.SHSkeletalMeshSocket_Interaction");
            byte(ends, u"m_Type") = 1, named(left, u"SocketName") = name(u"Left"), named(right, u"SocketName") = name(u"Right");
            for (ScriptObject* one : { &left, &ends, &right, static_cast<ScriptObject*>(nullptr), &make(u"Engine.SkeletalMeshSocket") })
                put(shape, u"Sockets", one);
            p.state.skeletons[&shape].bones = { name(u"Root") };
            FindHolds(machine, p.state, object);
            const ScriptArray& holds = list(object, u"m_EntryPoints");
            Expect(holds.count == 2 && InList(machine, object, u"m_EntryPoints", holds, 0).Get<ScriptName>(u"m_Name") == name(u"Right") && InList(machine, object, u"m_EntryPoints", holds, 1).Get<ScriptName>(u"m_Name") == name(u"Left"), "it has two places for hands");
        }

        // ---- A thing with solid bodies ----

        struct Solid
        {
            std::unique_ptr<Person> kept;
            ScriptObject *object = nullptr, *mesh = nullptr;
            Person& p() { return *kept; }
        };
        static constexpr Vector kThere{ 0, 0, 42.19f };
        auto first(Solid& s) { return BodyOf(machine, s.p().state, *reinterpret_cast<ScriptObject**>(list(*in(*s.mesh, u"PhysicsAssetInstance"), u"Bodies").data)); }
        auto place_of(Solid& s) { const Matrix at = solid(s.p()).PlaceOf(first(s)); return Vector{ at.m[3][0], at.m[3][1], at.m[3][2] }; }
        auto with_body(bool turns, bool along, bool side, int32_t looks = 0)
        {
            Solid s{ born() };
            Person& p = *s.kept;
            s.object = &heavy(p, kThere), s.mesh = in(*s.object, u"m_SkelMesh") = &make(u"SHGame.PushableObjectSkelComp"), ways(*s.object, turns, along, side);
            ScriptObject* const own = std::exchange(p.mesh, s.mesh);
            in(*s.mesh, u"Owner") = s.object, with_bones(p, false), Field<Rotator>(machine, *s.object, u"Rotation") = { 0, looks, 0 }, p.mesh = own, in(*s.object, u"m_Manipulator") = p.person;
            if (looks)
                matrix(*s.mesh, u"LocalToWorld") = place(kThere, { 0, looks, 0 }), solid(p).Put(first(s), place({ 0, 0, kThere.z + kHipsUp }, { 0, looks, 0 }));
            solid(p).SetGravity({}), vector(*p.person, u"Location") = { -100, 0, 42.19f };
            return s;
        }
        auto drives(Solid& s, const Vector& way, float angle, int frames)
        {
            for (int i = 0; i < frames; i++)
            {
                vector(*s.object, u"PhysDeltaTranslation") = way, vector(*s.object, u"PhysDeltaRotationAxis") = { 0, 0, 1 }, real(*s.object, u"PhysDeltaRotationAngle") = angle;
                TickPushed(machine, s.p().state, *s.object, 1.0f / 60);
                solid(s.p()).Step(1.0f / 60, 1.0f / 60, 4);
                FollowPushedBody(machine, s.p().state, *s.mesh);
            }
        }
        auto turned(ScriptObject& o) { return Field<Rotator>(machine, o, u"Rotation").yaw; }

        void Solidly()
        {
            {
                Solid s = with_body(false, true, false);
                Person& p = s.p();
                ScriptObject &object = *s.object, &mesh = *s.mesh;
                const Vector before = place_of(s);
                TakeHold(machine, p.state, object, *p.person);
                Expect(byte(object, u"Physics") == 10 && real(mesh, u"PhysicsWeight") == 1 && byte(mesh, u"RBChannel") == 5 && yes(object, u"bPhysMoveEnabled") && yes(mesh, u"bUpdatePhysActor") && solid(p).IsFree(first(s)) && solid(p).HasBlock(first(s)), "a thing that is held can be moved");
                Expect(Near(vector(object, u"DriftFixAxis"), { 1, 0, 0 }) && Near(vector(object, u"DriftFixLocation"), kThere), "along a line");
                const float mass = solid(p).MassOf(first(s));
                drives(s, { 0.5f, 0.5f, 0 }, 0.1f, 60);
                const Vector now = place_of(s);
                Expect(now.x > before.x + 25 && now.x < before.x + 31 && Near(now.y, before.y, 0.1f) && Near(now.z, before.z, 0.1f) && solid(p).MassOf(first(s)) == mass, "as fast as it is pushed, and only there");
                const Vector at = vector(object, u"Location"), who = vector(*p.person, u"Location");
                Expect(Near(at.x - kThere.x, now.x - before.x, 0.05f) && Near(at.y, 0, 0.1f) && Near(who.x, at.x - 100, 0.05f) && Near(who.z, 42.19f, 0.1f) && std::abs(turned(object)) < 20, "it goes where its body is, and who pushes goes along");
                Expect(Near(SpeedOfPushed(machine, p.state, object), solid(p).VelocityOf(first(s))) && SpeedOfPushed(machine, p.state, object).x > 25 && vector(object, u"PhysDeltaTranslation") == Vector{}, "its speed is that of the body");
                drives(s, {}, 0, 30);
                Expect(std::fabs(solid(p).VelocityOf(first(s)).x) < 0.5f, "it stops when nobody pushes");

                vector(object, u"Location").y = 3;
                Matrix aside = solid(p).PlaceOf(first(s));
                aside.m[3][1] += 3, solid(p).Put(first(s), aside);
                drives(s, {}, 0, 1);
                Expect(Near(vector(object, u"Location").y, 0, 0.1f) && Near(place_of(s).y, before.y, 0.1f), "and gets back onto its line");

                LetGo(machine, p.state, object, *p.person);
                Expect(byte(object, u"Physics") == 0 && real(mesh, u"PhysicsWeight") == 0 && byte(mesh, u"RBChannel") == 0 && !yes(object, u"bPhysMoveEnabled") && !yes(mesh, u"bUpdatePhysActor") && !solid(p).IsFree(first(s)) && !solid(p).HasBlock(first(s)) && p.state.solid->pushes.empty(), "until they let go");
                const Vector stays = vector(object, u"Location");
                drives(s, { 1, 0, 0 }, 0, 10);
                Expect(vector(object, u"Location") == stays, "then it stays");
                LetGo(machine, p.state, object, *p.person);
                TakeHold(machine, p.state, object, *p.person), TakeHold(machine, p.state, object, *p.person);
                Expect(p.state.solid->pushes.size() == 1 && solid(p).HasBlock(first(s)), "and can be taken again");
            }
            {
                Solid s = with_body(true, false, false);
                Person& p = s.p();
                TakeHold(machine, p.state, *s.object, *p.person);
                drives(s, { 1, 1, 0 }, 0.01f, 60);
                const float angle = float(turned(*s.object)) * std::numbers::pi_v<float> / 32768;
                const Vector who = vector(*p.person, u"Location");
                Expect(angle > 0.45f && angle < 0.62f && Near(vector(*s.object, u"Location"), kThere, 1.0f), "another only turns");
                Expect(Near(who, { -100 * std::cos(angle), -100 * std::sin(angle), 42.19f }, 1.5f) && std::abs(yaw(p) - turned(*s.object)) < 30, "and its person around it");
            }
            {
                Solid s = with_body(false, true, true);
                Person& p = s.p();
                TakeHold(machine, p.state, *s.object, *p.person);
                drives(s, { 0.2f, 0.4f, 0 }, 0, 60);
                const Vector way = vector(*s.object, u"Location");
                Expect(way.x > 8 && way.x < 13 && way.y > 19 && way.y < 25, "or goes anywhere");
            }
            {
                // Something that only the person would run into, 35 units to the side
                const auto stops = [&](const Vector& where) {
                    SolidBody wall;
                    wall.shape.blocks.push_back({ place({}), { 5, 5, 5 } }), wall.place = place(where), wall.is = wall.meets = 0xFFFFFFFF;
                    Solid s = with_body(false, false, true);
                    Person& p = s.p();
                    solid(p).Add(wall);
                    TakeHold(machine, p.state, *s.object, *p.person);
                    drives(s, { 0, 1, 0 }, 0, 60);
                    const float at = vector(*s.object, u"Location").y;
                    return at > 12 && at < 14 ? 1 : at > 59.5f ? 0 : -1;
                };
                Expect(stops({ -100, 40, 42 }) == 1 && stops({ -40, 40, 42 }) == 1, "what is in the way of the person stops it");
                Expect(stops({ -126, 40, 42 }) == 1 && stops({ -128, 40, 42 }) == 0 && stops({ 4, 40, 42 }) == 1 && stops({ 6, 40, 42 }) == 0, "from their back to the middle of the thing");
                Expect(stops({ -100, 40, 12 }) == 1 && stops({ -100, 40, 6 }) == 0 && stops({ -100, 40, 82 }) == 1 && stops({ -100, 40, 88.5f }) == 0, "and from the knees to the head");
            }
            {
                Solid s = with_body(false, true, false, kQuarter);
                Person& p = s.p();
                ScriptObject &object = *s.object, &mesh = *s.mesh;
                vector(object, u"PhysDeltaTranslation") = { 5, 6, 7 }, vector(object, u"PhysDeltaRotationAxis") = { 1, 2, 3 }, real(object, u"PhysDeltaRotationAngle") = 4;
                TakeHold(machine, p.state, object, *p.person);
                Expect(vector(object, u"PhysDeltaTranslation") == Vector{} && vector(object, u"PhysDeltaRotationAxis") == Vector{ 0, 0, 1 } && real(object, u"PhysDeltaRotationAngle") == 0, "it begins at rest");
                Expect(solid(p).KindOf(first(s)) == std::pair{ 1u << 26, 0x80000000u } && Near(vector(object, u"DriftFixAxis"), { 0, 1, 0 }), "as something that is pushed");
                const auto bone = [&](int32_t i) {
                    const Vector in_mesh = at(mesh, u"SpaceBases", i).Get<Vector>(u"Translation");
                    const Matrix& a = matrix(mesh, u"LocalToWorld");
                    return Vector{ in_mesh.x * a.m[0][0] + in_mesh.y * a.m[1][0] + a.m[3][0], in_mesh.x * a.m[0][1] + in_mesh.y * a.m[1][1] + a.m[3][1], in_mesh.z + a.m[3][2] };
                };
                yes(mesh, u"bAttached") = true, p.state.ticking = p.state.ticked_late = true;
                drives(s, { 0, 0.5f, 0 }, 0, 60);
                p.state.ticking = p.state.ticked_late = false;
                Expect(Near(vector(object, u"Location"), { 0, 30, 42.19f }, 0.2f) && Near(vector(*p.person, u"Location"), { -100, 30, 42.19f }, 0.2f) && std::abs(turned(object) - kQuarter) < 20, "along the line that it looks along");
                Expect(yes(mesh, u"bHasHadPhysicsBlendedIn") && !yes(mesh, u"bInUpdatePhysActor"), "its bones are where its bodies are");
                Expect(Near(matrix(mesh, u"LocalToWorld").m[3][1], 30, 0.2f) && Near(bone(1), { 0, 0.5f, 102.19f }, 0.01f), "but later they stay where they are in the world, until the mesh is told anew");

                byte(*p.mesh, u"RBChannel") = 2, LetGo(machine, p.state, object, *p.person);
                Expect(solid(p).KindOf(first(s)) == std::pair{ 1u << 31, 0xA0000000u }, "and is something usual again, which people meet");
            }
            {
                Solid s = with_body(false, true, true);
                Person& p = s.p();
                TakeHold(machine, p.state, *s.object, *p.person);
                yes(*s.mesh, u"bAttached") = true, vector(*s.object, u"PhysDeltaTranslation") = { 1, 0, 0 };
                TickPushed(machine, p.state, *s.object, 1.0f / 60), solid(p).Step(1.0f / 60, 1.0f / 60, 4);
                MoveComponent(machine, p.state, *s.mesh);
                Expect(vector(*s.object, u"Location").x > 0.2f && vector(*p.person, u"Location").x > -99.8f, "it is a part of how the mesh moves");
                ScriptObject* const none = std::exchange(in(*s.mesh, u"PhysicsAssetInstance"), nullptr);
                const Vector at = vector(*s.object, u"Location");
                FollowPushedBody(machine, p.state, *s.mesh), LetGo(machine, p.state, *s.object, *p.person), TickPushed(machine, p.state, *s.object, 0.1f);
                Expect(vector(*s.object, u"Location") == at && SpeedOfPushed(machine, p.state, *s.object) == vector(*s.object, u"Velocity") && yes(*s.object, u"bPhysMoveEnabled"), "without bodies nothing happens");
                in(*s.mesh, u"PhysicsAssetInstance") = none;
            }
        }

        void Run()
        {
            Beginning(), Going(), Ending(), Sounds(), Solidly();
        }
    };
}

int main() { return RunTest<PushingTests>(); }
