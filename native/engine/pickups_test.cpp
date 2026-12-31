// Things of the inventory that lie in the level, with people and things made here (no game data): where there is room for them, what is made
// around them, how they fall, and what goes when somebody takes them. The comparison with the original is native/parity/script_test.cpp.

#include "things_people.h"

#include "player_turn.h"
#include "saved_games.h"
#include "solid_bodies.h"
#include "solid_world.h"

namespace
{
    struct Pickups : Things
    {
        using Things::Things;

        // ---- Room for a thing ----

        void Room()
        {
            Holder h = holder();
            Person& p = world_of(h);
            ScriptObject& axe = weapon(u"axe");
            const auto finds = [&](bool its_own, const Vector& where, int32_t yaw = 0) {
                Vector found;
                Rotator turned;
                const bool own = FindFreePlace(machine, p.state, *p.person, axe, found, turned);
                if (own == its_own && Near(found, where, 0.01f) && std::abs(turned.yaw - yaw) < 2)
                    return true;
                std::printf("      %s: %f %f %f, yaw %d\n", own ? "its own" : "another", found.x, found.y, found.z, turned.yaw);
                return false;
            };
            put_at(axe, { 60, 0, 60 }, { 0, 4000, 0 });
            Expect(finds(true, { 60, 0, 60 }, 4000), "a thing stays where it is");
            const float high = vector(*p.person, u"Location").z;
            ScriptObject& wall = post(p, 40, 0);
            Expect(finds(false, { 0, 100, high }, 4000), "unless something is in between");
            blocks(wall, false);
            const bool through = finds(true, { 60, 0, 60 }, 4000);
            blocks(wall, true), vector(wall, u"Location"), yaw(p) = 16384;
            Expect(through && finds(false, { -100, 0, high }, 4000), "that stops people; other places are around the person");
            yaw(p) = 0, blocks(wall, false);
            ScriptObject& near_line = post(p, 40, 11); // 5 wide, and 8 around the way
            Expect(finds(false, { 0, 100, high }, 4000), "the way there has to be wide enough");
            blocks(near_line, false);

            // What it is made of has to have room, too.
            put_at(axe, { 60, 0, 60 });
            ScriptObject& setup = body(p, axe);
            ScriptObject& beside = post(p, 60, -40); // the lines go from one end to the other, which is here
            const auto fits = [&] {
                Vector found;
                Rotator turned;
                return FindFreePlace(machine, p.state, *p.person, axe, found, turned);
            };
            const auto alone = [&] { ResizeArray(Inside(machine, setup, u"AggGeom").ElementOf(u"BoxElems"), Inside(machine, setup, u"AggGeom").Get<ScriptArray>(u"BoxElems"), 0); };
            const bool nothing = fits();
            box(setup, 4, 60, 2);
            const bool shorter = fits();
            alone(), box(setup, 4, 80, 2);
            const bool longer = fits();
            Expect(nothing && shorter && !longer, "a box fits or does not");
            alone(), box(setup, 80, 4, 2);
            const bool across = fits();
            put_at(axe, { 60, 0, 60 }, { 0, 16384, 0 });
            Expect(across && !fits(), "as it is turned");
            put_at(axe, { 60, 0, 60 }), alone(), box(setup, 4, 60, 2, { 0, -10, 0 });
            const bool off = fits();
            alone(), box(setup, 4, 60, 2, { 0, -4, 0 });
            const bool near_it = fits();
            real(*in(axe, u"m_Mesh"), u"Scale") = 2;
            const bool larger = fits();
            real(*in(axe, u"m_Mesh"), u"Scale") = 1, vector(*in(axe, u"m_Mesh"), u"Scale3D") = { 1, 2, 1 };
            Expect(!off && near_it && !larger && !fits(), "where its body has it");
            vector(*in(axe, u"m_Mesh"), u"Scale3D") = { 1, 1, 1 }, alone(), box(setup, 4, 60, 2), at(*in(axe, u"m_Mesh"), u"SpaceBases", 1).Get<Vector>(u"Translation") = { 0, -10, 0 };
            const bool bone = fits();
            named(setup, u"BoneName") = name(u"handle");
            const bool unknown = fits();
            named(setup, u"BoneName") = {};
            const bool none = fits();
            named(setup, u"BoneName") = name(u"blade"), at(*in(axe, u"m_Mesh"), u"SpaceBases", 1).Get<Vector>(u"Translation") = {};
            Expect(!bone && unknown && none, "and where that bone is");

            // More than one line goes through a wide one.
            blocks(beside, false);
            ScriptObject& corner = post(p, 60 + 17, -28);
            alone(), box(setup, 20, 60, 2);
            const bool passes = fits();
            alone(), box(setup, 30, 60, 2);
            const bool touches = fits();
            alone(), box(setup, 10, 60, 40);
            Expect(passes && !touches && fits(), "its edges count");
            blocks(corner, false);
            ScriptObject &over = thing(p, u"Engine.Actor", { 60, -28, 60 + 17 }, 5, 4), &under = thing(p, u"Engine.Actor", { 60, -28, 60 - 17 }, 5, 4);
            alone(), box(setup, 2, 60, 20);
            const bool low = fits();
            alone(), box(setup, 2, 60, 30);
            const bool up = fits();
            blocks(over, false);
            const bool down = fits();
            blocks(under, false);
            Expect(low && !up && !down && fits(), "above and below");
            // The middle of a wide one: 48 wide has five steps
            ScriptObject& thin = thing(p, u"Engine.Actor", { 46, -40, 60 }, 2, 4);
            alone(), box(setup, 48, 90, 2);
            const bool in_the_middle = fits();
            Expect(!in_the_middle, "and what is in between");
            blocks(thin, false), alone();

            // Capsules and balls
            blocks(beside, true);
            const Members capsule = part(setup, u"SphylElems", {});
            capsule.Get<float>(u"Radius") = 2, capsule.Get<float>(u"Length") = 60;
            const bool upright = fits();
            capsule.Get<Matrix>(u"TM") = Matrix::FromRotationAndOrigin({ 0, 0, 16384 }, {});
            const bool lies = fits();
            capsule.Get<float>(u"Length") = 65.8f; // up to 34.9; the post begins at 35
            const bool just = fits();
            capsule.Get<float>(u"Length") = 70;
            const bool long_one = fits();
            capsule.Get<float>(u"Length") = 0;
            const Members ball = part(setup, u"SphereElems", { 4, -40, 16 }); // over the post, whose end is at 12
            ball.Get<float>(u"Radius") = 3.9f;
            const bool above = fits();
            ball.Get<float>(u"Radius") = 5;
            const bool in_it = fits();
            ball.Get<Matrix>(u"TM").m[3][0] = 7;
            Expect(upright && lies && just && !long_one && above && !in_it && fits(), "capsules and balls are boxes, too");
            blocks(beside, false);
            ResizeArray(ElementOf(machine, *in(axe, u"m_Mesh"), u"SpaceBases"), list(*in(axe, u"m_Mesh"), u"SpaceBases"), 1);
            Expect(fails([&] { fits(); }, "without a pose"), "a mesh has a pose");
            in(axe, u"m_Mesh") = nullptr;
            Expect(fails([&] { fits(); }, "something that it needs"), "a thing has a mesh");
        }

        void Around() // the places around somebody, one after the other
        {
            Holder h = holder();
            Person& p = world_of(h);
            ScriptObject& axe = weapon(u"axe");
            const float high = vector(*p.person, u"Location").z;
            put_at(axe, { 0, 100, high }), box(body(p, axe), 2, 140, 2);
            bool all = true;
            for (const auto& [post_at, next] : std::initializer_list<std::pair<Vector, Vector>>{ { { 0, 60, 0 }, { 100, 0, 0 } }, { { 60, 0, 0 }, { 70, -70, 0 } }, { { 40, -40, 0 }, { -70, 70, 0 } }, { { -40, 40, 0 }, { -100, 0, 0 } },
                                                                                                { { -60, 0, 0 }, { -70, -70, 0 } }, { { -40, -40, 0 }, { 0, -100, 0 } }, { { 0, -60, 0 }, { 0, 0, 0 } } })
            {
                post(p, post_at.x, post_at.y);
                Vector found;
                Rotator turned;
                const bool own = FindFreePlace(machine, p.state, *p.person, axe, found, turned);
                if (own || !Near(found, { next.x, next.y, high }, 0.01f))
                    all = false, std::printf("      %f %f %f instead of %f %f\n", found.x, found.y, found.z, next.x, next.y);
            }
            Expect(all, "eight places, then the person's own");
        }

        // ---- What lies there ----

        void Laying()
        {
            Holder h = holder();
            Person& p = world_of(h);
            const Around_ around = surroundings(p);
            ScriptObject &kept = fresh_cache(p), &axe = found_thing(u"axe"), &mesh = *in(axe, u"m_Mesh"), &skin = *in(mesh, u"SkeletalMesh");
            brings(u"axe", u"nothing");
            Inside(machine, *in(axe, u"m_Definition"), u"m_ModelAssets").Get<float>(u"m_ZDrawDist") = 700, yes(mesh, u"bSyncActorLocationToRootRigidBody") = false;
            socket(skin, u"plain", u"root"), byte(socket(skin, u"other", u"root", u"SHGame.SHSkeletalMeshSocket_Interaction"), u"m_Type") = 2;
            byte(socket(skin, u"grip", u"root", u"SHGame.SHSkeletalMeshSocket_Interaction"), u"m_Type") = 1, put(skin, u"Sockets", nullptr), byte(socket(skin, u"end", u"root", u"SHGame.SHSkeletalMeshSocket_Interaction"), u"m_Type") = 1;
            const Vector there{ 200, 30, 60 };
            const Rotator turned{ 0, 900, 0 };
            ScriptObject* const made_one = LayOut(machine, p.state, p.person, axe, there, turned, false);
            Expect(made_one && program.IsA(made_one->type->id, program.Find(u"SHGame.SHPickup")), "a pickup is made");
            if (!made_one)
                return;
            ScriptObject& one = *made_one;
            Expect(vector(one, u"Location") == there && Field<Rotator>(machine, one, u"Rotation").yaw == 900 && in(one, u"m_Item") == &axe && in(axe, u"m_Owner") == &one && in(one, u"m_Creater") == p.person, "around the thing");
            Expect(byte(one, u"m_State") == 0 && yes(one, u"m_Dynamic") && !yes(one, u"m_LevelRemoved") && !yes(one, u"m_Pickable"), "as it is at first");
            Expect(slot_of(one, u"Components") == &mesh && in(one, u"CollisionComponent") == &mesh && in(mesh, u"Owner") == &one && yes(mesh, u"bAttached") && real(mesh, u"CachedMaxDrawDistance") == 700 && yes(mesh, u"bSyncActorLocationToRootRigidBody") && byte(one, u"CollisionType") == 2,
                   "its mesh is what is there");
            ScriptObject& light = *in(one, u"m_DynLightEnv");
            Expect(in(mesh, u"LightEnvironment") == &light && yes(light, u"bEnabled") && yes(light, u"bAttached") && yes(light, u"bNeedsReattach") && slot_of(one, u"Components", 1) == &light, "with a light of its own");
            const auto colour = [&](const char16_t* n) { return Field<std::array<float, 4>>(machine, light, n); };
            Expect(yes(light, u"bDynamic") && !yes(light, u"bRequiresNonLatentUpdates") && !yes(light, u"bSynthesizeSHLight") && real(light, u"InvisibleUpdateTime") == 8 && real(light, u"MinTimeBetweenFullUpdates") == 0.2f && byte(light, u"LightShadowMode") == 1 &&
                       real(light, u"ModShadowFadeoutTime") == 0 && real(light, u"ModShadowFadeoutExponent") == 2 && count(light, u"ShadowFadeResolution") == 64 && colour(u"AmbientGlow") == std::array{ 0.0f, 0.0f, 0.0f, 0.0f } &&
                       colour(u"MaxModulatedShadowColor") == std::array{ 0.0125f, 0.0125f, 0.0125f, 1.0f } && real(light, u"LightDistance") == 20 && real(light, u"ShadowDistance") == 4 && real(light, u"LightingBoundsScale") == 0.5f && real(light, u"MinShadowAngle") == 40,
                   "a small one");
            const ScriptArray& aims = list(one, u"m_Targeting");
            Expect(aims.count == 2 && reinterpret_cast<ScriptName*>(aims.data)[0] == name(u"grip") && reinterpret_cast<ScriptName*>(aims.data)[1] == name(u"end"), "a hand aims for its places");
            Expect(list(*around.lists, u"m_Pickups").count == 1 && slot_of(*around.lists, u"m_Pickups") == &one && list(*around.lists, u"m_Interactions").count == 1 && slot_of(*around.lists, u"m_Interactions") == &one && real(*around.lists, u"m_TimeToUpdate") == 0, "it is known");
            const auto lit = [&](int32_t i) { return at(*around.glows, u"m_Actors", i); };
            const Members glows = at(*around.glows, u"m_Meshes", 0);
            Expect(list(*around.glows, u"m_Actors").count == 1 && lit(0).Get<ScriptObject*>(u"m_Actor") == &one && one.path.ends_with(lit(0).Get<std::u16string>(u"m_Name")) && lit(0).Get<std::u16string>(u"m_Name").find(u'.') == std::u16string::npos &&
                       !lit(0).Get<std::u16string>(u"m_Name").empty() && lit(0).Get<ScriptArray>(u"m_Components").count == 1 && *reinterpret_cast<int32_t*>(lit(0).Get<ScriptArray>(u"m_Components").data) == 0,
                   "it can glow");
            Expect(list(*around.glows, u"m_Meshes").count == 1 && glows.Get<ScriptObject*>(u"m_Mesh") == &mesh && glows.Get<int32_t>(u"m_RefCounter") == 1 && glows.Get<int32_t>(u"m_Mask") == 0 && glows.Get<ScriptArray>(u"m_Materials").count == 1 &&
                       reinterpret_cast<ScriptObject**>(glows.Get<ScriptArray>(u"m_Materials").data)[0] == slot_of(skin, u"Materials"),
                   "with those of its materials that can change");
            const auto saved = [&](int32_t i) { return at(*around.saves, u"RegistredEntries", i); };
            Expect(list(*around.saves, u"RegistredEntries").count == 1 && saved(0).Get<ScriptObject*>(u"Registrator") == &one && saved(0).Get<ScriptObject*>(u"Container") == kind(u"SHGame.SHPickupSaveData"), "a save has it");
            Expect(holds(kept, u"axe") == 1 && byte(axe, u"m_InHolster") == 0, "its animations are kept");

            // Others
            ScriptObject& again = *LayOut(machine, p.state, p.person, axe, there, turned, false);
            Expect(at(*around.glows, u"m_Meshes", 0).Get<int32_t>(u"m_RefCounter") == 2 && list(*around.glows, u"m_Meshes").count == 1 && *reinterpret_cast<int32_t*>(lit(1).Get<ScriptArray>(u"m_Components").data) == 0 && list(*around.lists, u"m_Pickups").count == 2 &&
                       list(*around.saves, u"RegistredEntries").count == 2 && saved(1).Get<ScriptObject*>(u"Registrator") == &again,
                   "two with one mesh");
            ScriptObject& pipe = found_thing(u"pipe");
            slot_of(*in(*in(pipe, u"m_Mesh"), u"SkeletalMesh"), u"Materials") = &make(u"Engine.MaterialInterface"), count(pipe, u"m_Flags") = 24, Inside(machine, *in(pipe, u"m_WeaponSpec"), u"m_10Basic").Get<bool>(u"m_Pickable") = true;
            ScriptObject& third = *LayOut(machine, p.state, p.person, pipe, there, turned, false);
            Expect(list(*around.glows, u"m_Actors").count == 3 && lit(2).Get<ScriptArray>(u"m_Components").count == 0 && list(*around.glows, u"m_Meshes").count == 1 && yes(third, u"m_Pickable") && list(*around.saves, u"RegistredEntries").count == 2,
                   "one that cannot change, that people can pick up again, and that is not saved");
            const auto saves_it = [&](int32_t flags, const char16_t* id) {
                ScriptObject& other = found_thing(id);
                const int32_t before = list(*around.saves, u"RegistredEntries").count;
                count(other, u"m_Flags") = flags, LayOut(machine, p.state, p.person, other, there, turned, false);
                return list(*around.saves, u"RegistredEntries").count - before;
            };
            Expect(saves_it(25, u"a") == 1 && saves_it(9, u"b") == 1 && saves_it(1, u"c") == 0 && saves_it(17, u"d") == 0, "only some things are saved");
            ScriptObject &shells = cartridges(u"shells", 2), &of_shells = *in(shells, u"m_Mesh");
            in(of_shells, u"Outer") = &shells, in(of_shells, u"SkeletalMesh") = nullptr;
            ScriptObject& ammo = *LayOut(machine, p.state, p.person, shells, there, turned, false);
            Expect(yes(ammo, u"m_Pickable") && list(ammo, u"m_Targeting").count == 0, "all cartridges can be picked up");
            ScriptObject &strange = found_thing(u"strange"), &early = found_thing(u"early");
            in(*in(strange, u"m_Mesh"), u"Outer") = nullptr, in(*in(early, u"m_Mesh"), u"SkeletalMesh") = nullptr;
            LayOut(machine, p.state, p.person, strange, there, turned, false);
            Expect(at(*around.glows, u"m_Meshes", list(*around.glows, u"m_Meshes").count - 1).Get<int32_t>(u"m_Mask") != 0, "a mesh that belongs to nothing gets materials of its own");

            // Alone
            p.state.entities = p.state.touched = p.state.saves = p.state.animations = nullptr;
            Expect(LayOut(machine, p.state, p.person, found_thing(u"lonely"), there, turned, false), "it needs nobody who knows of it");
            const Around_ later = surroundings(p);
            p.state.playing = false, LayOut(machine, p.state, p.person, early, there, turned, false), p.state.playing = true;
            Expect(list(*later.saves, u"RegistredEntries").count == 0 && list(*later.lists, u"m_Pickups").count == 1, "nothing is saved outside of the game");
            bool& collides = yes(*machine.DefaultObject(kind(u"SHGame.SHPickup")), u"bCollideWorld");
            collides = true;
            ScriptObject& buried = found_thing(u"buried");
            const Vector below_ground{ 0, 0, -50 };
            const bool refused = !LayOut(machine, p.state, p.person, buried, below_ground, turned, false) && !in(buried, u"m_Owner");
            const bool forced = LayOut(machine, p.state, p.person, buried, below_ground, turned, true);
            collides = false;
            Expect(refused && forced, "it needs room, or does not");
        }

        // ---- Falling ----

        void Falling()
        {
            Holder h = holder();
            Person& p = world_of(h);
            ScriptObject &one = *LayOut(machine, p.state, p.person, found_thing(u"axe"), { 200, 0, 60 }, {}, false), &mesh = *in(one, u"CollisionComponent");
            const Vector way{ 1, 2, 3 }, spin{ 4, 5, 6 };
            yes(one, u"m_Dynamic") = false;
            const auto passes = [&] { return !Inside(machine, mesh, u"RBCollideWithChannels").Get<bool>(u"Pawn"); };
            LetFall(machine, p.state, one, way, spin);
            Expect(yes(one, u"m_Dynamic") && yes(one, u"m_SpawnSplash") && byte(one, u"m_State") == 1 && falls.size() == 1 && falls[0].what == &one && falls[0].fast_for == -1 && falls[0].velocity == way && falls[0].spin == spin && yes(mesh, u"bNotifyRigidBodyCollision") && passes(),
                   "a thing falls past people");
            Expect(list(one, u"Timers").count == 1 && timer(one, 0).Get<ScriptName>(u"FuncName") == name(u"CheckForRigidBodySleepState") && timer(one, 0).Get<float>(u"Rate") == 0.5f && timer(one, 0).Get<bool>(u"bLoop") && timer(one, 0).Get<ScriptObject*>(u"TimerObj") == &one &&
                       timer(one, 0).Get<float>(u"TimerTimeDilation") == 1 && timer(one, 0).Get<float>(u"Count") == 0 && !timer(one, 0).Get<bool>(u"bPaused"),
                   "and looks twice a second whether it lies");
            yes(mesh, u"bNotifyRigidBodyCollision") = false;
            LetFly(machine, p.state, one, spin, way);
            Expect(byte(one, u"m_State") == 2 && falls.size() == 2 && falls[1].fast_for == 15 && falls[1].velocity == spin && falls[1].spin == way && !passes() && yes(mesh, u"bNotifyRigidBodyCollision") && list(one, u"Timers").count == 1, "or is thrown at them");

            // Timers
            timer(one, 0).Get<float>(u"Count") = 0.3f, timer(one, 0).Get<bool>(u"bPaused") = true;
            const ScriptName look = name(u"CheckForRigidBodySleepState");
            SetTimer(machine, one, 2, false, look);
            const bool anew = timer(one, 0).Get<float>(u"Rate") == 2 && timer(one, 0).Get<float>(u"Count") == 0 && !timer(one, 0).Get<bool>(u"bLoop") && !timer(one, 0).Get<bool>(u"bPaused");
            timer(one, 0).Get<bool>(u"bPaused") = true, timer(one, 0).Get<float>(u"Count") = 0.3f, SetTimer(machine, one, 0, true, look);
            Expect(anew && timer(one, 0).Get<float>(u"Rate") == 0 && timer(one, 0).Get<float>(u"Count") == 0.3f && !timer(one, 0).Get<bool>(u"bLoop") && !timer(one, 0).Get<bool>(u"bPaused"), "a timer is set again, or stopped");
            SetTimer(machine, one, 3, true, look, p.person), SetTimer(machine, one, 4, false, name(u"Other"));
            Expect(list(one, u"Timers").count == 3 && timer(one, 1).Get<ScriptObject*>(u"TimerObj") == p.person && timer(one, 1).Get<float>(u"Rate") == 3 && timer(one, 2).Get<float>(u"Rate") == 4, "one for each function and object");
            yes(one, u"bStatic") = true, SetTimer(machine, one, 4, false, name(u"Never"));
            Expect(list(one, u"Timers").count == 3, "scenery has none");
        }

        // ---- Taking it ----

        auto event_on(Person& p, ScriptObject& o) -> ScriptObject&
        {
            ScriptObject &event = make(u"SHGame.SeqEvent_OnUse"), &root = make(u"Engine.Sequence");
            yes(event, u"bEnabled") = yes(root, u"bEnabled") = true, in(event, u"ParentSequence") = &root, in(event, u"Originator") = &o, put(o, u"GeneratedEvents", &event), more(event, u"OutputLinks");
            (void)p;
            return event;
        }

        void Taking()
        {
            Holder h = holder();
            Person& p = world_of(h);
            const Around_ around = surroundings(p);
            ScriptObject &kept = fresh_cache(p), &axe = found_thing(u"axe"), &pipe = found_thing(u"pipe"), &mesh = *in(axe, u"m_Mesh");
            ScriptObject &action = make(u"SHGame.PawnActionPickUp"), &use = *(in(action, u"m_Desc") = &make(u"SHGame.SHInteraction")), &place = make(u"SHGame.SHPickupFactory");
            const auto take = [&](ScriptObject* what) { in(use, u"m_Target") = what, TakeFromLevel(machine, p.state, action); };
            Expect(fails([&] { take(nullptr); }, "nobody picks up"), "there is something to take");
            in(use, u"m_Instigator") = p.person;
            take(p.person);
            Expect(!yes(*p.person, u"bDeleteMe"), "something else stays");

            ScriptObject &other = *LayOut(machine, p.state, p.person, pipe, { 200, 0, 60 }, {}, false), &one = *LayOut(machine, p.state, &place, axe, { 300, 0, 60 }, {}, false);
            ScriptObject &event = event_on(p, place), &glow = make(u"SHGame.SHInteractionEffect_EnvironmentHighlighting"), &before = make(u"SHGame.SHInteractionEffect_EnvironmentHighlighting");
            at(*around.glows, u"m_Actors", 1).Get<ScriptObject*>(u"m_Effect") = &glow, in(glow, u"m_PrevEffect") = &before, yes(glow, u"m_Active") = yes(before, u"m_Active") = true;
            in(place, u"m_Pickup") = &one, byte(place, u"m_State") = 3, real(*around.lists, u"m_TimeToUpdate") = 5;
            socket(*in(mesh, u"SkeletalMesh"), u"end", u"root", u"SHGame.SHSkeletalMeshSocket_WeaponBreakup");
            put(mesh, u"SocketsData", &make(u"SHGame.SHSocketRTimeData"));
            take(&one);
            Expect(!slot_of(mesh, u"SocketsData"), "nobody follows its parts any more");
            Expect(yes(one, u"bDeleteMe") && list(one, u"Components").count == 1 && !in(mesh, u"Owner") && !yes(mesh, u"bAttached") && !in(mesh, u"LightEnvironment") && in(axe, u"m_Mesh") == &mesh, "what is taken loses its pickup, and keeps its mesh");
            Expect(list(*around.lists, u"m_Pickups").count == 1 && slot_of(*around.lists, u"m_Pickups") == &other && list(*around.lists, u"m_Interactions").count == 1 && slot_of(*around.lists, u"m_Interactions") == &other && real(*around.lists, u"m_TimeToUpdate") == 0, "nobody finds it any more");
            Expect(list(*around.glows, u"m_Actors").count == 1 && at(*around.glows, u"m_Actors", 0).Get<ScriptObject*>(u"m_Actor") == &other && !yes(glow, u"m_Active") && !yes(before, u"m_Active") && list(*around.saves, u"RegistredEntries").count == 1 &&
                       at(*around.saves, u"RegistredEntries", 0).Get<ScriptObject*>(u"Registrator") == &other,
                   "it does not glow, and is not saved");
            Expect(holds(kept, u"axe") <= 0 && holds(kept, u"pipe") == 1, "its animations are not kept for it");
            Expect(byte(place, u"m_State") == 5 && !in(place, u"m_Pickup") && list(place, u"Timers").count == 0 && count(event, u"TriggerCount") == 1 && in(event, u"Instigator") == p.person, "the place that made it is empty, for good, and the level hears of it");

            // Whoever stands in its light is drawn again.
            ScriptObject &light = *machine.DefaultObject(kind(u"Engine.DynamicLightEnvironmentComponent")), &out = make(u"Engine.SkeletalMeshComponent"), &round = *in(*p.person, u"CollisionComponent");
            put(light, u"AffectedComponents", &round), put(light, u"AffectedComponents", nullptr), put(light, u"AffectedComponents", &out);
            yes(round, u"bNeedsReattach") = yes(out, u"bNeedsReattach") = false;
            const bool was_there = yes(round, u"bAttached");
            RemoveActor(machine, p.state, *LayOut(machine, p.state, p.person, found_thing(u"lamp"), { 200, 90, 60 }, {}, false));
            Expect(was_there && yes(round, u"bNeedsReattach") && !yes(out, u"bNeedsReattach"), "whoever its light reaches is seen anew");
            ResizeArray(ElementOf(machine, light, u"AffectedComponents"), list(light, u"AffectedComponents"), 0);

            // The place itself
            ScriptObject& model = *(in(place, u"m_Model") = &make(u"Engine.SkeletalMeshComponent"));
            yes(event, u"bActive") = false, in(place, u"m_Pickup") = &other, real(place, u"m_SpawnTime") = 4;
            ScriptObject& shines = make(u"SHGame.SHInteractionEffect_EnvironmentHighlighting");
            const Members lit = more(*around.glows, u"m_Actors");
            lit.Get<ScriptObject*>(u"m_Actor") = &place, lit.Get<ScriptObject*>(u"m_Effect") = &shines, yes(shines, u"m_Active") = true;
            take(&place);
            Expect(byte(place, u"m_State") == 1 && yes(model, u"HiddenGame") && in(place, u"m_Pickup") == &other && !yes(shines, u"m_Active") && !lit.Get<ScriptObject*>(u"m_Effect"), "a place shows nothing");
            Expect(list(place, u"Timers").count == 1 && timer(place, 0).Get<ScriptName>(u"FuncName") == name(u"ReSpawnItem") && timer(place, 0).Get<float>(u"Rate") == 4 && !timer(place, 0).Get<bool>(u"bLoop") && count(event, u"TriggerCount") == 2, "for some time");
            yes(event, u"bActive") = false, real(place, u"m_SpawnTime") = -1, timer(place, 0).Get<float>(u"Rate") = 9, byte(place, u"m_State") = 0, p.state.touched = nullptr, take(&place);
            Expect(byte(place, u"m_State") == 1 && timer(place, 0).Get<float>(u"Rate") == 9, "or until somebody wants another");
            p.state.touched = around.glows;

            // One that nobody knows of
            ScriptObject &club = found_thing(u"club"), &last = *LayOut(machine, p.state, p.person, club, { 300, 0, 60 }, {}, false);
            HoldAnimations(machine, p.state, u"club", 0);
            p.state.playing = false, ForgetPickup(machine, p.state, last), p.state.playing = true;
            const bool kept_all = list(*around.lists, u"m_Pickups").count == 2 && holds(kept, u"club") == 2;
            p.state.entities = p.state.touched = p.state.saves = nullptr, ForgetPickup(machine, p.state, last);
            Expect(kept_all && list(*around.lists, u"m_Pickups").count == 2 && holds(kept, u"club") == 1, "outside of the game nothing is forgotten");
            p.state.saves = around.saves, count(club, u"m_Flags") = 0, p.state.animations = nullptr, ForgetPickup(machine, p.state, last);
            const bool not_saved = list(*around.saves, u"RegistredEntries").count == 2;
            count(club, u"m_Flags") = 8, ForgetPickup(machine, p.state, last), ForgetPickup(machine, p.state, last);
            Expect(not_saved && list(*around.saves, u"RegistredEntries").count == 1, "nor what is not saved");
            p.state.entities = around.lists, ResizeArray(ElementOf(machine, *around.lists, u"m_Pickups"), list(*around.lists, u"m_Pickups"), 0), ResizeArray(ElementOf(machine, *around.lists, u"m_Interactions"), list(*around.lists, u"m_Interactions"), 0);
            real(*around.lists, u"m_TimeToUpdate") = 5, ForgetPickup(machine, p.state, last);
            Expect(real(*around.lists, u"m_TimeToUpdate") == 5, "lists without it stay as they are");
        }

        // ---- Out of the hand ----

        void Dropping()
        {
            Holder h = holder();
            Person& p = world_of(h);
            const Around_ around = surroundings(p);
            ScriptObject &kept = fresh_cache(p), &axe = found_thing(u"axe"), &pipe = found_thing(u"pipe");
            for (int32_t i = 0; i < 3; i++)
                put(*p.mesh, u"SocketsData", nullptr);
            ScriptObject& moves = *(reinterpret_cast<ScriptObject**>(list(*p.mesh, u"SocketsData").data)[0] = &make(u"SHGame.SHSocketRTimeData"));
            vector(moves, u"CurrLinVel") = { 100, 60, 40 }, vector(moves, u"CurrAngVel") = { 100, 200, 300 };
            stow(h, axe), stow(h, pipe), in(axe, u"m_Owner") = p.person;
            DropFromHand(machine, p.state, *h.hands, 0);
            Expect(falls.empty() && slots(h) == 2, "an empty hand drops nothing");
            HoldAnimations(machine, p.state, u"axe", 1), TakeInHand(machine, p.state, *h.hands, 0, 0);
            put_at(axe, { 60, 0, 60 });
            const int32_t before = news(h);
            DropFromHand(machine, p.state, *h.hands, 0);
            ScriptObject* const lies = falls.empty() ? nullptr : falls[0].what;
            Expect(lies && in(*lies, u"m_Item") == &axe && in(*lies, u"m_Creater") == p.person && Near(vector(*lies, u"Location"), { 60, 0, 60 }) && falls[0].fast_for == -1 && in(axe, u"m_Owner") == lies, "what is dropped lies in the level");
            Expect(lies && Near(falls[0].velocity, { 50, 30, 20 }) && Near(falls[0].spin, { 8, 16, 24 }), "and goes on as the hand moved");
            Expect(!hand(h, 0).Get<ScriptObject*>(u"m_Item") && !hand(h, 0).Get<ScriptObject*>(u"m_Weapon") && hangs(h, axe).empty() && slots(h) == 1 && slot(h, 0).Get<ScriptObject*>(u"m_Item") == &pipe && yes(*h.bag, u"m_InformController") && count(axe, u"m_AttachPointIndex") == -1,
                   "the hand and the bag do not have it any more");
            Expect(news(h) == before + 1 && byte(last_news(h), u"m_Cause") == 3 && !in(last_news(h), u"m_Weapon") && count(last_news(h), u"m_AttachIndex") == 0 && holds(kept, u"axe") == 1, "the person knows");
            const auto drops = [&](const Vector& speed, const Vector& there) {
                ScriptObject& next = found_thing(u"next");
                vector(moves, u"CurrLinVel") = speed;
                TakeInHand(machine, p.state, *h.hands, 0, stow(h, next)), put_at(next, there), falls.clear(), DropFromHand(machine, p.state, *h.hands, 0);
                return falls.empty() ? Vector{ 9, 9, 9 } : falls[0].velocity;
            };
            const Vector fast = drops({ 600, 0, 800 }, { 60, 0, 60 }), up = drops({ 0, 0, 220 }, { 60, 0, 60 }), slow_up = drops({ 0, 0, 200 }, { 60, 0, 60 }), quick = drops({ 0, -900, 0 }, { 60, 0, 60 });
            Expect(Near(fast, { 120, 0, -160 }, 0.01f) && Near(up, { 0, 0, -110 }) && Near(slow_up, { 0, 0, 100 }) && Near(quick, { 0, -200, 0 }, 0.01f), "not too fast, and not up");
            ScriptObject& wall = post(p, 40, 0);
            Expect(drops({ 100, 0, 0 }, { 60, 0, 60 }) == Vector{} && falls[0].spin == Vector{} && Near(vector(*falls[0].what, u"Location").y, 100), "only down if there is no room for it");
            blocks(wall, false), yes(wall, u"bCollideActors") = false;
            named(*slot_of(*h.skin, u"Sockets"), u"SocketName") = name(u"elsewhere");
            Expect(drops({ 100, 0, 0 }, { 60, 0, 60 }) == Vector{}, "or if nobody knows how the hand moves");
            named(*slot_of(*h.skin, u"Sockets", 1), u"SocketName") = name(u"RightHand");
            Expect(drops({ 100, 0, 0 }, { 60, 0, 60 }) == Vector{}, "that hand");

            // The level hears of it.
            ScriptObject &graph = make(u"Engine.Sequence"), &event = make(u"SHGame.SeqEvent_Inventory");
            Field<std::u16string>(machine, event, u"m_ItemID") = u"next", byte(event, u"m_EventID") = 3;
            yes(*(in(event, u"ParentSequence") = &make(u"Engine.Sequence")), u"bEnabled") = yes(event, u"bEnabled") = true, more(event, u"OutputLinks"), more(event, u"OutputLinks"), more(event, u"OutputLinks"), more(event, u"OutputLinks");
            put(graph, u"SequenceObjects", &event), p.state.levels[0].graphs = { &graph };
            drops({}, { 60, 0, 60 });
            Expect(count(event, u"TriggerCount") == 1 && in(event, u"Instigator") == p.person, "the level hears of it");
            p.state.levels[0].graphs.clear();

            // Whoever touches what lies there takes it out of the level.
            ScriptObject &action = make(u"SHGame.PawnActionPickUp"), &use = *(in(action, u"m_Desc") = &make(u"SHGame.SHInteraction")), &found = *falls[0].what;
            in(use, u"m_Target") = &found, in(action, u"m_Item") = in(found, u"m_Item");
            TouchFound(machine, p.state, *h.hands, action);
            Expect(yes(found, u"bDeleteMe") && in(*in(action, u"m_Item"), u"m_Owner") == p.person, "a touch takes it out of the level");
            (void)around;
        }

        void PuttingDown()
        {
            Holder h = holder();
            Person& p = world_of(h);
            ScriptObject &kept = fresh_cache(p), &axe = found_thing(u"axe"), &pipe = found_thing(u"pipe");
            stow(h, pipe), stow(h, axe), HoldAnimations(machine, p.state, u"axe", 1), HoldAnimations(machine, p.state, u"axe", 1);
            count(axe, u"m_AttachPointIndex") = 0;
            Expect(!PutDown(machine, p.state, *h.hands, u"club") && !PutDown(machine, p.state, *h.hands, u"axe") && slots(h) == 2, "only what is in the bag and in no hand is put down");
            count(axe, u"m_AttachPointIndex") = -1, in(*h.bag, u"m_Hidden") = &axe, yes(axe, u"m_InHolster") = true;
            vector(*slot_of(*h.skin, u"Sockets", 1), u"RelativeLocation") = { 5, 6, 7 };
            for (int32_t i = 0; i < 3; i++)
                vector(*slot_of(*h.skin, u"Sockets", i), u"RelativeScale") = { 1, 1, 1 };
            Field<Rotator>(machine, *slot_of(*h.skin, u"Sockets", 1), u"RelativeRotation").yaw = 3000;
            named(*slot_of(*h.skin, u"Sockets", 1), u"BoneName") = name(u"root"), ResizeArray(ElementOf(machine, *p.mesh, u"SpaceBases"), list(*p.mesh, u"SpaceBases"), 1);
            at(*p.mesh, u"SpaceBases", 0).Get<Quaternion>(u"Rotation").w = 1, at(*p.mesh, u"SpaceBases", 0).Get<float>(u"Scale") = 1;
            Matrix place;
            const bool known = SocketOnMesh(machine, p.state, *p.mesh, u"LeftHand", place);
            const bool done = PutDown(machine, p.state, *h.hands, u"AXE");
            Expect(done && falls.size() == 1 && falls[0].velocity == Vector{} && falls[0].spin == Vector{} && in(*falls[0].what, u"m_Item") == &axe && !in(*h.bag, u"m_Hidden") && slots(h) == 1 && !yes(axe, u"m_InHolster") && holds(kept, u"axe") == 2, "it is put down");
            Expect(known && Near(vector(*falls[0].what, u"Location"), { place.m[3][0], place.m[3][1], place.m[3][2] }) && std::abs(Field<Rotator>(machine, *falls[0].what, u"Rotation").yaw - place.ToRotator().yaw) < 2, "where the left hand is");
            named(*slot_of(*h.skin, u"Sockets", 1), u"SocketName") = name(u"elsewhere"), in(*h.bag, u"m_Hidden") = &axe, Field<Rotator>(machine, *p.person, u"Rotation") = { 4000, 8192, 0 };
            const Vector& own = vector(*p.person, u"Location");
            Expect(PutDown(machine, p.state, *h.hands, u"pipe") && Near(vector(*falls[1].what, u"Location"), { own.x + 65.567f, own.y + 65.567f, own.z + 37.437f }, 0.05f) && Field<Rotator>(machine, *falls[1].what, u"Rotation").yaw == 8192 && in(*h.bag, u"m_Hidden") == &axe && slots(h) == 0, "or before the person");
        }

        // ---- What a saved game says of what lies there ----

        void Saving()
        {
            Holder h = holder();
            Person& p = world_of(h);
            surroundings(p), RegisterSavedGames(machine, p.state);
            ScriptObject &axe = found_thing(u"axe"), &one = *LayOut(machine, p.state, p.person, axe, { 200, 0, 60 }, { 0, 5000, 0 }, false), &data = make(u"SHGame.SHPickupSaveData");
            real(*in(axe, u"m_Mesh"), u"CachedMaxDrawDistance") = 900;
            const auto save = [&](ScriptObject& what, ScriptObject& to, bool game) { p.state.saving = game, machine.Tell(what, u"Save", &to); };
            save(one, data, true);
            Expect(Near(vector(data, u"m_Location"), { 200, 0, 60 }, 0.01f) && std::abs(Field<Rotator>(machine, data, u"m_Rotation").yaw - 5000) < 2 && real(data, u"m_MaxDrawDist") == 900 && !yes(data, u"m_PhysActive") && !yes(one, u"m_LevelRemoved"), "where it lies, and from how far it is seen");
            Expect(Inside(machine, data, u"m_ItemData").Get<ScriptObject*>(u"m_Class") == kind(u"SHGame.SHInventory_Weapon") && Inside(machine, data, u"m_ItemData").Get<int32_t>(u"m_Flags") == 8, "and what it is");
            save(one, data, false);
            Expect(yes(one, u"m_LevelRemoved"), "its level goes");

            ScriptObject &place = make(u"SHGame.SHPickupFactory"), &of_place = make(u"SHGame.SHPickupFactorySaveData");
            const auto state = [&](uint8_t how, uint8_t now, ScriptObject* what) {
                byte(place, u"m_SpawnType") = how, byte(place, u"m_State") = now, in(place, u"m_Pickup") = what;
                return save(place, of_place, true), count(of_place, u"m_State");
            };
            yes(place, u"m_Enabled") = true;
            Expect(state(1, 3, nullptr) == 5 && state(0, 3, nullptr) == 3 && state(1, 2, nullptr) == 2 && yes(of_place, u"m_Enabled") && vector(of_place, u"m_PickupLoc") == Vector{}, "a place whose thing is gone is empty");
            Expect(state(1, 3, &one) == 3 && Near(vector(of_place, u"m_PickupLoc"), { 200, 0, 60 }, 0.01f) && Field<Rotator>(machine, of_place, u"m_PickupRot").yaw == 5000 && in(place, u"m_Pickup") == &one && !yes(one, u"bDeleteMe"), "or has it");
            save(place, of_place, false);
            Expect(yes(one, u"bDeleteMe") && !in(place, u"m_Pickup") && byte(place, u"m_State") == 3, "which goes with it");
            Expect(state(1, 3, &one) == 5 && !in(place, u"m_Pickup"), "for good");
            state(0, 3, &one), save(place, of_place, false);
            Expect(in(place, u"m_Pickup") == &one, "what is gone is not taken away again");
        }

        // ---- An actor goes where its body falls ----

        auto body_of(Person& p, ScriptObject& mesh, int32_t i) { return BodyOf(machine, p.state, slot_of(*in(mesh, u"PhysicsAssetInstance"), u"Bodies", i)); }

        // By the first body, which is 50 beside the middle of the mesh
        void SavingBodies(Person& p, ScriptObject& one, ScriptObject& mesh)
        {
            SolidWorld& solid = p.state.solid->world;
            const SolidWorld::Id id = body_of(p, mesh, 0);
            ScriptObject &data = make(u"SHGame.SHPickupSaveData"), &place = make(u"SHGame.SHPickupFactory"), &of_place = make(u"SHGame.SHPickupFactorySaveData"), &item = *in(one, u"m_Item");
            RegisterSavedGames(machine, p.state), p.state.saving = true;
            const uint8_t before = std::exchange(byte(one, u"Physics"), uint8_t(10));
            ScriptObject* const had = std::exchange(in(item, u"m_Mesh"), &mesh);
            const auto saved = [&] { return machine.Tell(one, u"Save", &data), vector(data, u"m_Location"); };
            solid.Put(id, Matrix::FromRotationAndOrigin({ 0, 16384, 0 }, { 500, 600, 700 })), solid.Wake(id, true);
            Expect(Near(saved(), { 550, 600, 700 }, 0.05f) && std::abs(Field<Rotator>(machine, data, u"m_Rotation").yaw - 16384) < 2 && yes(data, u"m_PhysActive"), "what falls is where its body has it");
            in(place, u"m_Pickup") = &one, byte(place, u"m_State") = 3, machine.Tell(place, u"Save", &of_place);
            Expect(Near(vector(of_place, u"m_PickupLoc"), { 550, 600, 700 }, 0.05f) && std::abs(Field<Rotator>(machine, of_place, u"m_PickupRot").yaw - 16384) < 2, "also for the place that it comes from");
            ScriptArray &setups = list(*in(mesh, u"PhysicsAsset"), u"BodySetup"), &bodies = list(*in(mesh, u"PhysicsAssetInstance"), u"Bodies");
            for (ScriptArray* const none : { &setups, &bodies })
            {
                const int32_t count_ = std::exchange(none->count, 0);
                Expect(fails([&] { saved(); }, "without a body"), "it has one"), none->count = count_;
            }
            ScriptName& bone = named(*slot_of(*in(mesh, u"PhysicsAsset"), u"BodySetup"), u"BoneName");
            const ScriptName own = std::exchange(bone, name(u"nowhere"));
            Expect(fails([&] { saved(); }, "a bone that is not there"), "for one of its bones"), bone = own;
            ScriptObject*& first = slot_of(*in(mesh, u"PhysicsAssetInstance"), u"Bodies");
            ScriptObject* const real_one = std::exchange(first, &make(u"Engine.RB_BodyInstance"));
            Expect(fails([&] { saved(); }, "that is not there"), "in the world"), first = real_one;
            byte(one, u"Physics") = 0;
            Expect(Near(saved(), vector(one, u"Location"), 0.05f), "what lies still is where it was put");
            byte(one, u"Physics") = before, in(item, u"m_Mesh") = had, p.state.saving = false;
        }

        void Follows(Person& p, ScriptObject& one, ScriptObject& mesh)
        {
            SolidWorld& solid = p.state.solid->world;
            ScriptObject &bones = *in(mesh, u"PhysicsAssetInstance"), &main = *slot_of(bones, u"Bodies"), &info = *p.info;
            const SolidWorld::Id id = body_of(p, mesh, 0);
            int32_t out = 0;
            bool still_there = true;
            machine.Register(u"Engine.Actor.FellOutOfWorld", [&](NativeCall& call) {
                out += call.Get<ScriptObject*>(0) == in(info, u"KillZDamageType") ? 1 : 100;
                if (!still_there)
                    yes(one, u"bDeleteMe") = true;
            });
            in(info, u"KillZDamageType") = kind(u"SHGame.SHPickup"), in(one, u"WorldInfo") = &info, byte(one, u"Physics") = 10, yes(one, u"bIsMoving") = false;
            const auto is_at = [&](const Vector& where) { return Near(vector(one, u"Location"), where, 0.01f); };
            const auto goes = [&](const Vector& where, const Vector& speed = {}, const Vector& spin = {}) {
                solid.Put(id, Matrix::FromRotationAndOrigin({ 0, 5000, 0 }, where)), solid.SetVelocity(id, speed, spin), FollowBody(machine, p.state, one);
            };
            // The body is 50 away from the pickup, whose place is that of its mesh
            vector(one, u"Location") = { 200, 0, 60 }, Field<Rotator>(machine, one, u"Rotation") = {}, put_at(*in(one, u"m_Item"), { 200, 0, 60 }), vector(main, u"Velocity") = { 7, 8, 9 };
            goes({ 230, 10, 90 }, { 100, 20, 30 }, { 1, 2, 3 });
            Expect(is_at({ 230, 10, 90 }) && yes(one, u"bIsMoving") && Field<Rotator>(machine, one, u"Rotation") == Rotator{}, "it goes where the first body is, but does not turn");
            Expect(Near(vector(one, u"Velocity"), { 100, 20, 30 }) && Near(vector(one, u"AngularVelocity"), { 1, 2, 3 }) && Near(vector(main, u"Velocity"), { 100, 20, 30 }) && vector(main, u"PreviousVelocity") == Vector{ 7, 8, 9 }, "as quickly");
            const auto settle = [&](const Vector& where) { vector(one, u"Location") = where, put_at(*in(one, u"m_Item"), where); };
            settle({ 230, 10, 90 }), goes({ 230.005f, 10.005f, 90.005f });
            const bool almost = vector(one, u"Location") == Vector{ 230, 10, 90 } && !yes(one, u"bIsMoving");
            goes({ 230.005f, 10.005f, 90.005f });
            Expect(almost && !yes(one, u"bIsMoving") && vector(one, u"Location") == Vector{ 230, 10, 90 }, "it lies still when that is hardly another place");
            bool all = true;
            for (const Vector& by : { Vector{ 0.02f, 0, 0 }, Vector{ 0, 0.02f, 0 }, Vector{ 0, 0, 0.02f } })
                settle({ 230, 10, 90 }), yes(one, u"bIsMoving") = false, goes(vector(one, u"Location") + by), all = all && yes(one, u"bIsMoving") && !(vector(one, u"Location") == Vector{ 230, 10, 90 });
            settle({ 230, 10, 90 }), yes(one, u"bIsMoving") = false, yes(one, u"bAlwaysEncroachCheck") = true, goes({ 230, 10, 90 });
            Expect(all && yes(one, u"bIsMoving"), "else it moves, or if it always looks for what is there");
            yes(one, u"bAlwaysEncroachCheck") = false;
            Field<Rotator>(machine, one, u"Rotation").yaw = 16384, vector(one, u"Location") = { 230, 10, 90 }, Field<Matrix>(machine, mesh, u"LocalToWorld") = Matrix::FromRotationAndOrigin({}, { 230, 10, 90 });
            goes({ 230, 10, 90 });
            Expect(std::abs(Field<Rotator>(machine, one, u"Rotation").yaw - 16384) < 2 && !yes(one, u"bIsMoving"), "it stays turned as it is to its mesh");
            Field<Rotator>(machine, one, u"Rotation") = {}, vector(one, u"Location") = { 230, 10, 90 }, Field<Matrix>(machine, mesh, u"LocalToWorld") = Matrix::FromRotationAndOrigin({}, { 240, 10, 90 });
            goes({ 300, 10, 90 });
            Expect(is_at({ 290, 10, 90 }), "and as far from it");

            // Out of the level
            settle({ 230, 10, 90 }), out = 0;
            ScriptObject& wall = thing(p, u"Engine.Actor", { 330, 10, 90 }, 10, 50);
            blocks(wall, true), yes(wall, u"bWorldGeometry") = true;
            goes({ 400, 10, 90 });
            const bool unasked = out == 0 && is_at({ 400, 10, 90 });
            settle({ 230, 10, 90 }), yes(one, u"bPhysRigidBodyOutOfWorldCheck") = true, goes({ 250, 10, 90 });
            const bool free_way = out == 0 && is_at({ 250, 10, 90 });
            settle({ 230, 10, 90 }), goes({ 400, 10, 90 });
            const bool hears = out == 1 && is_at({ 400, 10, 90 });
            settle({ 230, 10, 90 }), still_there = false, goes({ 400, 10, 90 });
            Expect(unasked && free_way && hears && out == 2 && is_at({ 230, 10, 90 }), "through a wall it leaves the world");
            yes(one, u"bDeleteMe") = yes(one, u"bPhysRigidBodyOutOfWorldCheck") = false, still_there = true, out = 0;
            settle({ 230, 10, -5001 }), goes({ 0, 0, 0 });
            const bool below = out == 1 && is_at({});
            settle({ 230, 10, -5001 }), still_there = false, goes({ 0, 0, 0 });
            Expect(below && out == 2 && is_at({ 230, 10, -5001 }), "and below it");
            yes(one, u"bDeleteMe") = false, still_there = true, settle({ 230, 10, 90 }), byte(one, u"Physics") = 0, goes({ 100, 0, 0 });
            Expect(is_at({ 230, 10, 90 }), "it stays if it does not fall");
            byte(one, u"Physics") = 10;

            // Those that do not follow
            const auto gives = [&](const Vector& speed) {
                vector(one, u"Velocity") = { 1, 1, 1 }, vector(one, u"AngularVelocity") = { 2, 2, 2 }, goes({ 100, 0, 0 });
                return is_at({ 230, 10, 90 }) && vector(one, u"Velocity") == speed;
            };
            yes(mesh, u"bSyncActorLocationToRootRigidBody") = false;
            const bool none = gives({}) && vector(one, u"AngularVelocity") == Vector{};
            yes(mesh, u"bSyncActorLocationToRootRigidBody") = true, count(bones, u"RootBodyIndex") = -1;
            const bool no_first = gives({ 1, 1, 1 });
            count(bones, u"RootBodyIndex") = 0, in(mesh, u"PhysicsAssetInstance") = nullptr, vector(one, u"Velocity") = { 1, 1, 1 }, FollowBody(machine, p.state, one);
            const bool no_bones = is_at({ 230, 10, 90 }) && vector(one, u"Velocity") == Vector{ 1, 1, 1 };
            in(mesh, u"PhysicsAssetInstance") = &bones, in(one, u"CollisionComponent") = nullptr;
            const bool no_mesh = gives({ 1, 1, 1 });
            in(one, u"CollisionComponent") = &mesh, HoldBones(machine, p.state, mesh, true), solid.Put(id, Matrix::FromRotationAndOrigin({}, { 260, 10, 90 })), FollowBody(machine, p.state, one);
            Expect(none && no_first && no_bones && no_mesh && is_at({ 260, 10, 90 }) && vector(one, u"Velocity") == Vector{}, "a held one is followed without speed; without a body nothing is");
            HoldBones(machine, p.state, mesh, false);
            // One body for all of it: the pickup turns with it
            count(mesh, u"bUseSingleBodyPhysics") = 1, in(mesh, u"BodyInstance") = &main, settle({ 230, 10, 90 }), goes({ 250, 10, 90 });
            const bool whole = is_at({ 250, 10, 90 }) && std::abs(Field<Rotator>(machine, one, u"Rotation").yaw - 5000) < 3;
            in(mesh, u"BodyInstance") = nullptr, FollowBody(machine, p.state, one);
            Expect(whole && is_at({ 250, 10, 90 }), "with a single body it turns, too");
            count(mesh, u"bUseSingleBodyPhysics") = 0, Field<Rotator>(machine, one, u"Rotation") = {}, settle({ 230, 10, 90 });
        }

        // ---- What pulls on bodies ----

        void Pulls(Person& p, ScriptObject& one, ScriptObject& mesh)
        {
            SolidWorld& solid = p.state.solid->world;
            ScriptObject &info = *p.info, &water = make(u"Engine.PhysicsVolume"), &first = *slot_of(*in(mesh, u"PhysicsAssetInstance"), u"Bodies"), &second = *slot_of(*in(mesh, u"PhysicsAssetInstance"), u"Bodies", 1);
            const SolidWorld::Id id = body_of(p, mesh, 0), other = body_of(p, mesh, 1);
            const float mass = solid.MassOf(id);
            real(info, u"RBPhysicsGravityScaling") = 2, real(first, u"CustomGravityFactor") = real(second, u"CustomGravityFactor") = 1; // -2000
            in(one, u"PhysicsVolume") = in(info, u"PhysicsVolume") = &water, real(water, u"MaxDampingForce") = 1.0e6f;
            const auto after = [&](const Vector& before, float seconds = 0.1f) {
                solid.SetVelocity(id, before, {}), solid.SetVelocity(other, before, {}), PullBody(machine, p.state, one, seconds);
                return solid.VelocityOf(id);
            };
            const bool nothing = Near(after({ 10, 20, 30 }), { 10, 20, 30 }, 0.001f);
            real(first, u"CustomGravityFactor") = 1.5f;
            const bool more = Near(after({ 10, 20, 30 }), { 10, 20, -70 }, 0.01f) && Near(solid.VelocityOf(other), { 10, 20, 30 }, 0.001f);
            real(first, u"CustomGravityFactor") = 0;
            Expect(nothing && more && Near(after({ 10, 20, 30 }), { 10, 20, 230 }, 0.02f), "a gravity of its own");
            solid.Wake(id, false), PullBody(machine, p.state, one, 0.1f);
            Expect(!solid.IsAwake(id), "does not wake it");
            real(first, u"CustomGravityFactor") = 1, real(water, u"RigidBodyDamping") = -3;
            const bool never = Near(after({ 100, 0, 0 }), { 100, 0, 0 }, 0.001f);
            real(water, u"RigidBodyDamping") = 0.25f;
            const bool little = Near(after({ 100, 0, 0 }), { 97.5f, 0, 0 }, 0.001f);
            real(water, u"RigidBodyDamping") = 2;
            const bool slower = Near(after({ 100, 50, -20 }), { 80, 40, -16 }, 0.01f) && Near(solid.VelocityOf(other), { 80, 40, -16 }, 0.01f);
            vector(water, u"ZoneVelocity") = { 200, 0, 10 };
            Expect(never && little && slower && Near(after({ 100, 50, -20 }), { 120, 40, -14 }, 0.01f), "water slows it down to its own speed");
            real(first, u"CustomGravityFactor") = 1.5f;
            Expect(Near(after({ 100, 50, -20 }), { 120, 40, -114 }, 0.02f), "both, from the speed before");
            real(first, u"CustomGravityFactor") = 1, vector(water, u"ZoneVelocity") = {}, real(water, u"MaxDampingForce") = 3 * mass; // 150 a second: metres
            const Vector slow = after({ 200, 100, -200 }); // the force would be four times as much
            Expect(Near(slow, { 190, 95, -190 }, 0.02f), "with so much force at most");
            real(water, u"MaxDampingForce") = 1.0e6f, solid.Wake(id, false), solid.SetVelocity(id, { 100, 0, 0 }, {});
            PullBody(machine, p.state, one, 0.1f);
            const bool awake = solid.IsAwake(id);
            solid.SetVelocity(id, {}, {}), solid.Wake(id, false), PullBody(machine, p.state, one, 0.1f);
            Expect(awake && !solid.IsAwake(id), "what lies in still water sleeps on");

            in(water, u"BrushComponent") = &make(u"Engine.PrimitiveComponent");
            const bool parts_no = !fails([&] { after({ 1, 0, 0 }); }, "some bones");
            yes(mesh, u"bPerBoneVolumeEffects") = true;
            const bool parts = fails([&] { after({ 1, 0, 0 }); }, "some bones");
            yes(mesh, u"bPerBoneVolumeEffects") = false, in(water, u"BrushComponent") = nullptr;
            HoldBones(machine, p.state, mesh, true), PullBody(machine, p.state, one, 0.1f), HoldBones(machine, p.state, mesh, false);
            Expect(parts_no && parts, "bones that are in it, and those that are not");
            count(mesh, u"bUseSingleBodyPhysics") = 1, in(mesh, u"BodyInstance") = &first;
            const bool single = Near(after({ 100, 50, -20 }), { 80, 40, -16 }, 0.01f) && Near(solid.VelocityOf(other), { 100, 50, -20 }, 0.01f);
            in(mesh, u"BodyInstance") = nullptr;
            const bool without = Near(after({ 100, 0, 0 }), { 100, 0, 0 }, 0.01f);
            count(mesh, u"bUseSingleBodyPhysics") = 0, in(one, u"CollisionComponent") = nullptr;
            Expect(single && without && Near(after({ 100, 0, 0 }), { 100, 0, 0 }, 0.01f), "a single body, or none");
            in(one, u"CollisionComponent") = &mesh, in(one, u"PhysicsVolume") = nullptr, real(first, u"CustomGravityFactor") = 1.5f;
            const bool nowhere = Near(after({ 100, 0, 0 }), { 100, 0, -100 }, 0.02f);
            in(one, u"PhysicsVolume") = &water, real(first, u"CustomGravityFactor") = 1;
            Expect(nowhere, "there may be no volume");
            // Both parts of a frame
            const auto frame = [&](bool leaves) {
                vector(one, u"Location") = { 230, 10, 90 }, put_at(*in(one, u"m_Item"), { 230, 10, 90 }), yes(one, u"bDeleteMe") = leaves;
                solid.Put(id, Matrix::FromRotationAndOrigin({}, { 260, 10, 90 })), solid.SetVelocity(id, { 100, 0, 0 }, {}), MoveWithBody(machine, p.state, one, 0.1f);
                yes(one, u"bDeleteMe") = false;
                return std::pair(vector(one, u"Location").x, solid.VelocityOf(id).x);
            };
            const auto [there, slowed] = frame(false);
            const auto [stays, quick] = frame(true);
            Expect(std::fabs(there - 260) < 0.01f && std::fabs(slowed - 80) < 0.01f && stays == 230 && std::fabs(quick - 100) < 0.01f, "it follows and is pulled, unless it is about to go");
            byte(one, u"Physics") = 10, solid.SetVelocity(id, { 100, 0, 0 }, {}), PerformPhysics(machine, p.state, one, 0.1f);
            Field<Rotator>(machine, one, u"RotationRate").yaw = 0x30000;
            const bool round = !fails([&] { PerformPhysics(machine, p.state, one, 0.1f); }, "turns by itself");
            Field<Rotator>(machine, one, u"RotationRate").yaw = 1005;
            const int32_t faced = Field<Rotator>(machine, one, u"Rotation").yaw;
            Expect(std::fabs(solid.VelocityOf(id).x - 64) < 0.01f && round, "this is its way to move"), PerformPhysics(machine, p.state, one, 0.1f);
            const int32_t faces = Field<Rotator>(machine, one, u"Rotation").yaw;
            if (faces - faced != 100)
                std::printf("      from %d to %d\n", int(faced), int(faces));
            Expect(faces - faced == 100, "while it turns by itself");
            Field<Rotator>(machine, one, u"RotationRate") = {}, in(one, u"PhysicsVolume") = in(info, u"PhysicsVolume") = &info;
        }

        // ---- Pushes from scripts ----

        void Pushes(Person& p, ScriptObject& mesh)
        {
            SolidWorld& solid = p.state.solid->world;
            ScriptObject& bones = *in(mesh, u"PhysicsAssetInstance");
            const SolidWorld::Id first = body_of(p, mesh, 0), second = body_of(p, mesh, 1);
            const float mass = solid.MassOf(first), its = solid.MassOf(second);
            const auto push = [&](const Vector& by, const Vector& where = {}, ScriptName bone = {}, bool speed = false) {
                for (const SolidWorld::Id id : { first, second })
                    solid.SetVelocity(id, {}, {}), solid.Wake(id, false);
                machine.Tell(mesh, u"AddImpulse", by, where, bone, speed);
            };
            push({ 10 * mass, 0, 0 });
            const bool plain = Near(solid.VelocityOf(first), { 10, 0, 0 }, 0.001f) && solid.SpinOf(first) == Vector{} && solid.IsAwake(first) && !solid.IsAwake(second);
            push({ 10, 0, 0 }, {}, {}, true);
            const bool quick = Near(solid.VelocityOf(first), { 10, 0, 0 }, 0.001f);
            push({ 10 * its, 0, 0 }, {}, name(u"root"));
            const bool named_one = Near(solid.VelocityOf(second), { 10, 0, 0 }, 0.001f) && solid.VelocityOf(first) == Vector{};
            push({ 10, 0, 0 }, {}, name(u"nobody"));
            Expect(plain && quick && named_one && solid.VelocityOf(first) == Vector{} && solid.VelocityOf(second) == Vector{}, "a push, on the first body or that of a bone");
            const Vector middle = solid.CentreOf(first);
            push({ mass, 0, 0 }, middle + Vector{ 0, 10, 0 });
            const Vector turns = solid.SpinOf(first);
            bool each = turns.z < 0 && Near(solid.VelocityOf(first), { 1, 0, 0 }, 0.01f);
            solid.Put(first, Matrix::FromRotationAndOrigin({}, { 0, 0, 0 })); // so that two of the numbers can be 0
            for (const Vector& where : { Vector{ 5, 0, 0 }, Vector{ 0, 5, 0 }, Vector{ 0, 0, 5 } })
                push({ 2 * mass, 3 * mass, 5 * mass }, solid.CentreOf(first) + where), each = each && !Near(solid.SpinOf(first), {}, 0.001f);
            Expect(each && fails([&] { push({ 1, 0, 0 }, { 1, 2, 3 }, {}, true); }, "one place"), "at a place it turns the body");
            yes(mesh, u"bEnableClothSimulation") = true, push({ 1, 0, 0 });
            const bool cloth = fails([&] { push({ 1, 0, 0 }, { 1, 0, 0 }); }, "cloth");
            yes(mesh, u"bEnableClothSimulation") = false, yes(mesh, u"bEnableSoftBodySimulation") = true;
            Expect(cloth && fails([&] { push({ 1, 0, 0 }, { 0, 0, 1 }); }, "cloth") && fails([&] { push({ 1, 0, 0 }, { 0, 1, 0 }); }, "cloth"), "cloth is not written");
            yes(mesh, u"bEnableSoftBodySimulation") = false;
            HoldBones(machine, p.state, mesh, true), push({ 10, 0, 0 });
            ScriptObject* const asset = std::exchange(in(mesh, u"PhysicsAsset"), nullptr);
            const bool no_asset = fails([&] { push({ 1, 0, 0 }, {}, name(u"root")); }, "without an asset");
            in(mesh, u"PhysicsAsset") = asset, in(mesh, u"PhysicsAssetInstance") = nullptr, in(mesh, u"BodyInstance") = slot_of(bones, u"Bodies", 1), HoldBody(machine, p.state, mesh, true);
            in(mesh, u"PhysicsAssetInstance") = &bones, HoldBones(machine, p.state, mesh, false), in(mesh, u"PhysicsAssetInstance") = nullptr, push({ 10 * its, 0, 0 });
            const bool single = Near(solid.VelocityOf(second), { 10, 0, 0 }, 0.001f);
            in(mesh, u"BodyInstance") = nullptr, push({ 10, 0, 0 }), in(mesh, u"PhysicsAssetInstance") = &bones;
            Expect(no_asset && single, "a mesh with one body");
        }

        // ---- What they do by themselves ----

        void EachFrame(Person& p, ScriptObject& one, ScriptObject& mesh)
        {
            SolidWorld& solid = p.state.solid->world;
            const SolidWorld::Id id = body_of(p, mesh, 0), other = body_of(p, mesh, 1);
            const auto ticks = [&](ScriptObject& o) { TickSpecial(machine, p.state, o, 0.25f); };
            bool& was = yes(one, u"bRigidBodyWasAwake");
            solid.SetVelocity(id, { 1, 0, 0 }, {}), solid.Wake(id, true), was = false, ticks(one);
            const bool not_asked = !was;
            yes(one, u"bCallRigidBodyWakeEvents") = true, ticks(one);
            const bool wakes = was;
            solid.Wake(id, false), solid.Wake(other, false), ticks(one);
            const bool sleeps = !was;
            in(one, u"CollisionComponent") = nullptr, was = true, ticks(one), in(one, u"CollisionComponent") = &mesh;
            Expect(not_asked && wakes && sleeps && was, "a body falls asleep and wakes");
            yes(one, u"bCallRigidBodyWakeEvents") = was = false;
            ScriptObject* const item = std::exchange(in(one, u"m_Item"), &make(u"SHGame.SHInventory_GadgetRecorder"));
            const bool lamp = fails([&] { ticks(one); }, "without something that it needs");
            in(one, u"m_Item") = nullptr;
            Expect(lamp && fails([&] { ticks(one); }, "without a thing"), "a lamp that lies there still does what it does each frame");
            in(one, u"m_Item") = item;

            // One that its level takes away
            ScriptObject& gone = make(u"SHGame.SHPickup");
            const auto stays = [&](ScriptObject& o) { ticks(o); return !yes(o, u"bDeleteMe"); };
            in(gone, u"m_Item") = item, yes(gone, u"m_LevelRemoved") = false, byte(gone, u"Role") = 3, p.state.levels[0].actors.push_back(&gone);
            const bool there = stays(gone);
            yes(gone, u"m_LevelRemoved") = true;
            Expect(there && !stays(gone) && !yes(gone, u"m_LevelRemoved") && stays(one), "it goes with its level");
            yes(gone, u"m_LevelRemoved") = true, ticks(gone);

            // A part of a weapon that broke
            byte(*machine.DefaultObject(kind(u"SHGame.SHSimplePhysObject")), u"Role") = 3;
            const auto piece = [&](float life, float falls_for) -> ScriptObject& {
                ScriptObject& o = make(u"SHGame.SHSimplePhysObject");
                p.state.levels[0].actors.push_back(&o), byte(o, u"Role") = 3, real(o, u"m_LifeTime") = life, real(o, u"m_PhysTime") = falls_for;
                return o;
            };
            ScriptObject &part = piece(0.5f, 1), &old = piece(0.25f, 0.25f), &ever = piece(0, 0), &lies = piece(1, 0.25f), &leaves = piece(0.25f, 1);
            const bool lives = stays(part) && real(part, u"m_LifeTime") == 0.25f && real(part, u"m_PhysTime") == 0.75f, ends = !stays(part) && real(part, u"m_PhysTime") == 0.75f;
            yes(leaves, u"bPendingDelete") = true;
            Expect(lives && ends && !stays(old) && stays(ever) && stays(leaves) && real(leaves, u"m_LifeTime") == 0.25f && real(leaves, u"m_PhysTime") == 0.75f, "a part is there for some time");
            Expect(fails([&] { ticks(lies); }, "DisablePhysics") && real(lies, u"m_LifeTime") == 0.75f && real(lies, u"m_PhysTime") == 0, "and falls for some");
            ticks(lies);
            Expect(real(lies, u"m_LifeTime") == 0.5f, "once");
        }

        // ---- Its solid bodies ----

        void Solid()
        {
            Holder h = holder();
            Person& p = world_of(h);
            EngineState& state = p.state;
            RegisterSolidBodies(machine, state), RegisterPickups(machine, state), RegisterAttaching(machine, state);
            ScriptObject &engine = *(state.engine = &make(u"Engine.GameEngine")), &matter = *(in(engine, u"DefaultPhysMaterial") = &make(u"Engine.PhysicalMaterial"));
            real(matter, u"Density") = 1, state.bodies = true, state.world = &make(u"Engine.Object");
            ScriptObject &axe = found_thing(u"axe"), &mesh = *in(axe, u"m_Mesh");
            yes(mesh, u"HiddenGame") = true;
            machine.Tell(axe, u"EnablePhysAsset", false, false);
            Expect(!in(mesh, u"PhysicsAssetInstance") && !yes(mesh, u"HiddenGame"), "a mesh without bodies is only shown");
            yes(mesh, u"bHasPhysicsAssetInstance") = false;

            // Two bodies: one of the first bone and one 50 further
            ScriptObject &first = body(p, axe, { 0, 50, 0 }), &asset = *in(mesh, u"PhysicsAsset"), &second = make(u"Engine.RB_BodySetup"), &like = *(in(asset, u"DefaultInstance") = &make(u"Engine.PhysicsAssetInstance"));
            state.skeletons[in(mesh, u"SkeletalMesh")].parents = { 0, 0 }, state.skeletons[in(mesh, u"SkeletalMesh")].rest = { {}, { { 0, 0, 0, 1 }, { 0, 50, 0 } } }, state.skeletons[in(mesh, u"SkeletalMesh")].details = { { { 0, 1 }, {}, false } };
            named(second, u"BoneName") = name(u"root"), put(asset, u"BodySetup", &second), box(first, 10, 10, 10), box(second, 10, 10, 10), state.apart[&asset] = { { 0, 1 } };
            for (ScriptObject* one : { &first, &second })
                real(*one, u"MassScale") = 1;
            for (int32_t i = 0; i < 2; i++)
            {
                ScriptObject& one = make(u"Engine.RB_BodyInstance");
                put(like, u"Bodies", &one), yes(one, u"bEnableCollisionResponse") = true;
            }
            yes(like, u"bInitBodies") = true, real(*machine.DefaultObject(kind(u"Engine.RB_BodyInstance")), u"InstanceMassScale") = 1;
            ScriptObject& like_it = *machine.DefaultObject(kind(u"SHGame.SHPickup"));
            real(like_it, u"DrawScale") = 1, vector(like_it, u"DrawScale3D") = { 1, 1, 1 }, yes(like_it, u"bMovable") = true;
            ScriptObject& one = *LayOut(machine, state, p.person, axe, { 200, 0, 60 }, {}, false);
            const auto id = [&](int32_t i) { return BodyOf(machine, state, slot_of(*in(mesh, u"PhysicsAssetInstance"), u"Bodies", i)); };
            const auto solid = [&]() -> SolidWorld& { return state.solid->world; };
            yes(mesh, u"bSkelCompFixed") = true;
            machine.Tell(axe, u"EnablePhysAsset", true, false);
            Expect(in(mesh, u"PhysicsAssetInstance") && id(0) && id(1) && yes(mesh, u"bHasPhysicsAssetInstance") && !solid().IsFree(id(0)) && !solid().IsFree(id(1)) && !solid().IsFast(id(0)) && yes(mesh, u"bPhysicsAssetFixed"), "a thing gets its solid bodies");
            const Matrix at_first = solid().PlaceOf(id(0)), at_second = solid().PlaceOf(id(1));
            Expect(Near({ at_first.m[3][0], at_first.m[3][1], at_first.m[3][2] }, { 200, 50, 60 }, 0.01f) && Near({ at_second.m[3][0], at_second.m[3][1], at_second.m[3][2] }, { 200, 0, 60 }, 0.01f), "where its bones are");
            machine.Tell(axe, u"EnablePhysAsset", true, true);
            Expect(!solid().IsFree(id(0)) && solid().IsFast(id(0)) && solid().IsFast(id(1)), "bodies that are there stay as they are, but may be quick");
            machine.Tell(axe, u"EnablePhysAsset", false, false);
            const bool still_fast = solid().IsFast(id(0));
            machine.Tell(axe, u"EnablePhysAsset", false, true);
            Expect(still_fast && !solid().IsFast(id(0)) && !solid().IsFast(id(1)), "or not");
            GiveBoneBodies(machine, state, mesh, false);
            const bool gone = !in(mesh, u"PhysicsAssetInstance") && !yes(mesh, u"bHasPhysicsAssetInstance") && solid().Count() == 0;
            GiveBoneBodies(machine, state, mesh, false), yes(mesh, u"bHasPhysicsAssetInstance") = true, GiveBoneBodies(machine, state, mesh, true);
            Expect(gone && !in(mesh, u"PhysicsAssetInstance"), "they are made and taken away once");
            yes(mesh, u"bHasPhysicsAssetInstance") = false, machine.Tell(axe, u"EnablePhysAsset", true, true);
            Expect(solid().IsFree(id(0)) && solid().IsFree(id(1)) && solid().IsFast(id(0)), "free ones");
            GiveBoneBodies(machine, state, mesh, false);
            const ScriptFunction& enable = *machine.FindFunction(axe, name(u"EnablePhysAsset"));
            std::vector<std::byte> block(enable.type->size);
            block[size_t(enable.parameters[0]->offset)] = std::byte{ 1 };
            machine.Call(axe, enable, block.data(), nullptr, 2);
            Expect(solid().IsFree(id(0)) && solid().IsFast(id(0)), "also when nobody says whether they are free");

            // How they move
            const auto speed = [&](int32_t i) { return solid().VelocityOf(id(i)); };
            const auto spin = [&](int32_t i) { return solid().SpinOf(id(i)); };
            machine.Tell(mesh, u"SetRBLinearVelocity", Vector{ 10, 20, 30 }, false);
            const bool goes = Near(speed(0), { 10, 20, 30 }, 0.01f) && Near(speed(1), { 10, 20, 30 }, 0.01f);
            machine.Tell(mesh, u"SetRBLinearVelocity", Vector{ 5, 0, 0 }, true);
            const bool further = Near(speed(0), { 15, 20, 30 }, 0.01f) && Near(speed(1), { 15, 20, 30 }, 0.01f);
            machine.Tell(mesh, u"SetRBLinearVelocity", Vector{ 0, 0, 7 }, false);
            Expect(goes && further && Near(speed(0), { 0, 0, 7 }, 0.01f) && spin(0) == Vector{}, "bodies are given a speed");
            count(*in(mesh, u"PhysicsAssetInstance"), u"RootBodyIndex") = 1;
            machine.Tell(mesh, u"SetRBAngularVelocity", Vector{ 1, 2, 3 }, false); // around the one at y 0; the other is 50 further along y
            const bool turns = Near(spin(0), { 1, 2, 3 }) && Near(spin(1), { 1, 2, 3 }) && Near(speed(0), { -150, 0, 50 }, 0.05f) && Near(speed(1), {}, 0.05f);
            machine.Tell(mesh, u"SetRBAngularVelocity", Vector{ 1, 0, 0 }, true);
            Expect(turns && Near(spin(0), { 2, 2, 3 }) && Near(speed(0), { -150, 0, 100 }, 0.05f), "and turn around the first of them");
            count(*in(mesh, u"PhysicsAssetInstance"), u"RootBodyIndex") = 0;
            machine.Tell(mesh, u"SetRBAngularVelocity", Vector{ 1, 2, 3 }, false);
            const bool other_way = Near(speed(1), { 150, 0, -50 }, 0.05f) && Near(speed(0), {}, 0.05f);
            for (const int32_t none : { -1, 2 })
                count(*in(mesh, u"PhysicsAssetInstance"), u"RootBodyIndex") = none, machine.Tell(mesh, u"SetRBAngularVelocity", Vector{ 9, 9, 9 }, false);
            Expect(other_way && Near(spin(0), { 1, 2, 3 }), "whichever that is");
            count(*in(mesh, u"PhysicsAssetInstance"), u"RootBodyIndex") = 0;
            solid().Wake(id(1), false), solid().SetFree(id(1), false), machine.Tell(mesh, u"SetRBLinearVelocity", Vector{ 1, 1, 1 }, false), machine.Tell(mesh, u"SetRBAngularVelocity", Vector{}, false);
            Expect(solid().SpinOf(id(0)) == Vector{} && Near(speed(0), {}, 0.05f) && !solid().IsFree(id(1)), "only the free ones");
            machine.Tell(mesh, u"SetRBLinearVelocity", Vector{ 1, 1, 1 }, false);
            solid().Wake(id(0), true);
            const bool awake = machine.AskWith(mesh, u"RigidBodyIsAwake", ScriptName{});
            solid().Wake(id(0), false);
            Expect(awake && !machine.AskWith(mesh, u"RigidBodyIsAwake", ScriptName{}) && fails([&] { machine.AskWith(mesh, u"RigidBodyIsAwake", name(u"blade")); }, "one bone"), "they move or lie still");
            HoldBones(machine, state, mesh, false);
            const bool both = solid().IsFree(id(0)) && solid().IsFree(id(1));
            HoldBones(machine, state, mesh, true);
            Expect(both && !solid().IsFree(id(0)) && !solid().IsFree(id(1)), "they are let go and held");
            // They are pushed, and what slows them down
            count(*in(mesh, u"PhysicsAssetInstance"), u"RootBodyIndex") = 1, HoldBones(machine, state, mesh, false);
            machine.Tell(mesh, u"SetRBLinearVelocity", Vector{}, false), machine.Tell(mesh, u"SetRBAngularVelocity", Vector{}, false);
            const float heavy = solid().MassOf(id(1));
            solid().Wake(id(1), false), PushBody(machine, state, mesh, { 10 * heavy, 0, 20 * heavy });
            Expect(heavy > 0 && Near(speed(1), { 10, 0, 20 }, 0.01f) && Near(speed(0), {}, 0.01f) && solid().IsAwake(id(1)), "the first of them is pushed");
            HoldBones(machine, state, mesh, true), PushBody(machine, state, mesh, { heavy, 0, 0 });
            const bool stays = Near(speed(1), { 10, 0, 20 }, 0.01f);
            count(*in(mesh, u"PhysicsAssetInstance"), u"RootBodyIndex") = -1, PushBody(machine, state, mesh, { heavy, 0, 0 });
            count(*in(mesh, u"PhysicsAssetInstance"), u"RootBodyIndex") = 0;
            Expect(stays, "if it is free; until time passes it keeps the speed it had");
            const auto after = [&](float linear, float angular) { // half a second
                solid().SetGravity({}), HoldBones(machine, state, mesh, false), DampBones(machine, state, mesh, linear, angular);
                machine.Tell(mesh, u"SetRBAngularVelocity", Vector{}, false), machine.Tell(mesh, u"SetRBLinearVelocity", Vector{ 100, 0, 0 }, false), solid().SetVelocity(id(1), { 100, 0, 0 }, { 0, 0, 2 });
                for (int32_t i = 0; i < 30; i++)
                    solid().Step(1.0f / 60, 1.0f / 60, 1);
                return std::pair{ speed(1).x, spin(1).z };
            };
            const auto slow = after(1, 0), turns_slowly = after(0, 1);
            Expect(slow.first < 65 && slow.first > 55 && Near(slow.second, 2, 0.05f) && Near(turns_slowly.first, 100, 0.5f) && turns_slowly.second < 1.3f && turns_slowly.second > 1.1f, "they slow down as they should");
            ScriptObject& bones = *in(mesh, u"PhysicsAssetInstance");
            machine.Tell(bones, u"SetAllBodiesFixed", true);
            const bool all_held = !solid().IsFree(id(0)) && !solid().IsFree(id(1));
            machine.Tell(bones, u"SetAllBodiesFixed", false);
            Expect(all_held && solid().IsFree(id(0)) && solid().IsFree(id(1)), "scripts hold them");
            ResizeArray(ElementOf(machine, one, u"Components"), list(one, u"Components"), 1), in(mesh, u"LightEnvironment") = nullptr; // light is tested elsewhere
            SavingBodies(p, one, mesh), Follows(p, one, mesh), Pulls(p, one, mesh), Pushes(p, mesh), EachFrame(p, one, mesh);
            put(bones, u"Constraints", &make(u"Engine.RB_ConstraintInstance")), machine.Tell(bones, u"SetAllBodiesFixed", true);
            const bool tied = !solid().IsFree(id(0));
            machine.Tell(bones, u"SetAllBodiesFixed", false);
            Expect(tied && solid().IsFree(id(0)), "with joints too");
            ResizeArray(ElementOf(machine, bones, u"Constraints"), list(bones, u"Constraints"), 0);
            machine.Tell(mesh, u"SetHasPhysicsAssetInstance", false);
            const bool without = !in(mesh, u"PhysicsAssetInstance");
            PushBody(machine, state, mesh, { 1, 1, 1 }), machine.Tell(mesh, u"SetHasPhysicsAssetInstance", true);
            Expect(without && in(mesh, u"PhysicsAssetInstance"), "and take them away");
            HoldBones(machine, state, mesh, true);

            put(*in(mesh, u"PhysicsAssetInstance"), u"Constraints", &make(u"Engine.RB_ConstraintInstance")), put(asset, u"ConstraintSetup", &make(u"Engine.RB_ConstraintSetup"));
            HoldBones(machine, state, mesh, true), HoldBones(machine, state, mesh, false);
            Expect(solid().IsFree(id(0)), "also with a joint that holds nothing"), HoldBones(machine, state, mesh, true);
            ResizeArray(ElementOf(machine, *in(mesh, u"PhysicsAssetInstance"), u"Constraints"), list(*in(mesh, u"PhysicsAssetInstance"), u"Constraints"), 0), ResizeArray(ElementOf(machine, asset, u"ConstraintSetup"), list(asset, u"ConstraintSetup"), 0);

            // Thrown, it meets people.
            byte(mesh, u"RBChannel") = 0;
            const uint32_t before = solid().KindOf(id(0)).second;
            LetFly(machine, state, one, {}, {});
            Expect(!(before & 1u << 29) && (solid().KindOf(id(0)).second & 1u << 29), "what is thrown hits people");
            HoldBones(machine, state, mesh, false), WakeBodies(machine, state, mesh);
            const bool was_awake = IsAwake(machine, state, mesh);
            LieDown(machine, state, one, Lying::Still);
            Expect(was_awake && !IsAwake(machine, state, mesh), "what lies there from the beginning is asleep");
            ScriptObject &action = make(u"SHGame.PawnActionPickUp"), &use = *(in(action, u"m_Desc") = &make(u"SHGame.SHInteraction"));
            in(use, u"m_Target") = &one, TakeFromLevel(machine, state, action);
            Expect(!in(mesh, u"PhysicsAssetInstance") && solid().Count() == 0 && yes(one, u"bDeleteMe"), "what is taken has no bodies");

            // One body for all of it
            ScriptObject& whole = *LayOut(machine, state, p.person, axe, { 200, 0, 60 }, {}, false);
            count(mesh, u"bUseSingleBodyPhysics") = 1, MakeBody(machine, state, mesh, false);
            const SolidWorld::Id only = in(mesh, u"BodyInstance") ? BodyOf(machine, state, in(mesh, u"BodyInstance")) : 0;
            Expect(only && solid().IsFree(only), "one body for the whole mesh");
            if (only)
            {
                machine.Tell(mesh, u"SetRBLinearVelocity", Vector{ 1, 2, 3 }, false), machine.Tell(mesh, u"SetRBAngularVelocity", Vector{ 4, 5, 6 }, false);
                const bool set = Near(solid().VelocityOf(only), { 1, 2, 3 }) && Near(solid().SpinOf(only), { 4, 5, 6 });
                machine.Tell(mesh, u"SetRBAngularVelocity", Vector{ 1, 1, 1 }, true);
                const bool more_spin = Near(solid().SpinOf(only), { 5, 6, 7 }) && Near(solid().VelocityOf(only), { 1, 2, 3 });
                solid().Wake(only, false);
                Expect(set && more_spin && !machine.AskWith(mesh, u"RigidBodyIsAwake", name(u"blade")), "moves alone");
                solid().SetFree(only, false), machine.Tell(mesh, u"SetRBLinearVelocity", Vector{ 9, 9, 9 }, false);
                Expect(!Near(solid().VelocityOf(only), { 9, 9, 9 }), "unless it is held");
            }
            (void)whole;
            state.bodies = false;
        }

        void Natives() // what the scripts of things ask of their mesh
        {
            Holder h = holder();
            Person& p = world_of(h);
            RegisterSolidBodies(machine, p.state), RegisterPickups(machine, p.state), RegisterAttaching(machine, p.state);
            ScriptObject &axe = found_thing(u"axe"), &mesh = *in(axe, u"m_Mesh"), &skin = *in(mesh, u"SkeletalMesh");
            socket(skin, u"a", u"root"), socket(skin, u"b", u"root", u"SHGame.SHSkeletalMeshSocket_WeaponBreakup"), put(mesh, u"SocketsData", nullptr), put(mesh, u"SocketsData", nullptr);
            machine.Tell(mesh, u"EnableSocketRTimeDataByClass", kind(u"SHGame.SHSkeletalMeshSocket_WeaponBreakup"), true);
            const bool of_kind = !slot_of(mesh, u"SocketsData") && slot_of(mesh, u"SocketsData", 1);
            machine.Tell(mesh, u"EnableSocketRTimeDataByClass", static_cast<ScriptObject*>(nullptr), true);
            const bool any = slot_of(mesh, u"SocketsData");
            machine.Tell(mesh, u"EnableSocketRTimeDataByClass", kind(u"SHGame.SHSkeletalMeshSocket_WeaponBreakup"), false);
            Expect(of_kind && any && slot_of(mesh, u"SocketsData") && !slot_of(mesh, u"SocketsData", 1), "scripts follow sockets");
            machine.Tell(mesh, u"SetNotifyRigidBodyCollision", true);
            const bool notes = yes(mesh, u"bNotifyRigidBodyCollision");
            machine.Tell(mesh, u"SetNotifyRigidBodyCollision", false);
            Expect(notes && !yes(mesh, u"bNotifyRigidBodyCollision"), "and hear of collisions");

            ScriptObject &round = thing(p, u"Engine.Actor", { 400, 0, 60 }, 10, 10), &main = *in(round, u"CollisionComponent");
            const auto anew = [&](ScriptObject& c, const auto& change) { return yes(c, u"bNeedsReattach") = false, change(), yes(c, u"bNeedsReattach"); };
            ScriptObject& lamp = make(u"Engine.DynamicLightEnvironmentComponent");
            const bool lights = anew(main, [&] { SetLightEnvironment(machine, p.state, main, &lamp); }), again = anew(main, [&] { SetLightEnvironment(machine, p.state, main, &lamp); }), dark = anew(main, [&] { SetLightEnvironment(machine, p.state, main, nullptr); });
            Expect(lights && !again && dark && in(main, u"PreviousLightEnvironment") == &lamp, "another light is seen");
            const bool gone = anew(main, [&] { Hide(machine, p.state, main, true); }), still = anew(main, [&] { Hide(machine, p.state, main, true); });
            Expect(gone && !still && anew(main, [&] { Hide(machine, p.state, main, false); }), "and whether it is hidden");
            const auto collides = [&](bool collide, bool block, bool always) {
                yes(main, u"bNeedsReattach") = false, machine.Tell(main, u"SetActorCollision", collide, block, always);
                return yes(main, u"CollideActors") == collide && yes(main, u"BlockActors") == block && yes(main, u"AlwaysCheckCollision") == always;
            };
            const bool same = collides(true, false, true) && !yes(main, u"bNeedsReattach"), off = collides(false, true, false) && yes(main, u"bNeedsReattach"), on = collides(true, false, false) && yes(main, u"bNeedsReattach");
            Expect(same && off && on, "whether they meet actors");
            // Who stands there already is found when it always looks.
            ScriptObject& near_it = thing(p, u"Engine.Actor", { 405, 0, 60 }, 10, 10);
            blocks(round, false), blocks(near_it, false);
            const auto touches = [&] { return list(round, u"Touching").count; };
            const int32_t at_first = touches();
            collides(false, false, false), collides(true, true, false);
            const int32_t passes = touches();
            collides(false, false, false), collides(true, false, true);
            Expect(at_first == 0 && passes == 0 && touches() == 1, "and find those that are there");
        }

        void Run()
        {
            Room(), Around(), Laying(), Falling(), Taking(), Dropping(), PuttingDown(), Natives(), Saving();
            try // without the library for solid bodies
            {
                Solid();
            }
            catch (const std::exception& e)
            {
                if (!std::string_view(e.what()).starts_with("built without"))
                    throw;
                std::puts(e.what()); // the rest is tested
            }
        }
    };
}

int main() { return RunTest<Pickups>(); }
