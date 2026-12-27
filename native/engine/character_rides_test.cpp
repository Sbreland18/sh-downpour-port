// Characters who ride on something that a film moves, and characters who are hurt, with people made here (no game data). The comparison with the original is native/parity/script_test.cpp.

#include "character_states_people.h"

#include "test_package.h"

namespace
{
    struct Rides : People
    {
        using People::People;

        enum Child
        {
            kCenter, kLeft, kRight,
        };

        // Somebody at {0, 0} and a train at {300, 0} with a seat 20 above its middle. A film moves the train.
        struct Rider
        {
            Actor a;
            Branch ways, harm;
            ScriptObject *state = nullptr, *action = nullptr, *train = nullptr, *body = nullptr, *shape = nullptr, *film = nullptr, *moves = nullptr, *track = nullptr, *set = nullptr, *input = nullptr, *way = nullptr;
            Person& p() const { return *a.p; }
        };
        static constexpr uint32_t kRiding = 25;

        template <class T>
        void fill(ScriptObject& o, const char16_t* what, const std::vector<T>& with)
        {
            ScriptArray& to = list(o, what);
            ResizeArray(ElementOf(machine, o, what), to, 0), InsertInArray(ElementOf(machine, o, what), to, 0, int32_t(with.size()));
            std::copy(with.begin(), with.end(), reinterpret_cast<T*>(to.data));
        }

        // The seat is at each of these places, a second apart. What carries it is one up.
        void goes(Rider& r, const std::vector<Vector>& places)
        {
            ScriptObject& ride = make(u"Engine.AnimSequence");
            in(ride, u"Outer") = r.set, named(ride, u"SequenceName") = name(u"ride"), real(ride, u"SequenceLength") = float(places.size() - 1), real(ride, u"RateScale") = 1, count(ride, u"NumFrames") = int32_t(places.size()), byte(ride, u"RotationCompressionFormat") = 1;
            Bytes keys;
            const auto add = [&](const Vector& v) {
                for (const float x : { v.x, v.y, v.z })
                    keys.U32(std::bit_cast<uint32_t>(x));
            };
            add({}), add({ 0, 0, 1 }), add({});
            for (const Vector& v : places)
                add(v);
            fill(ride, u"CompressedTrackOffsets", std::vector<int32_t>{ 12, 1, 0, 1, 36, int32_t(places.size()), 24, 1 }), fill(ride, u"CompressedByteStream", keys.data);
            fill(*r.set, u"Sequences", std::vector<ScriptObject*>{ &ride });
        }

        auto rider()
        {
            Rider r{ able(u"SHGame.AnimStateRide", u"SHGame.PawnActionRideEnter"), {}, {} };
            Person& p = r.p();
            r.state = r.a.body, r.ways = grow(p, *p.body, u"Ride", { u"RideCenter", u"RideLeft", u"RideRight" }), r.harm = grow(p, *p.arms, u"Damage", { u"Other", u"OnRide" });
            leads(*r.state, u"SHGame.PawnActionRideLeave", *p.stand);
            for (ScriptObject* one : r.ways.plays)
                in(*one, u"AnimSeq") = nullptr, named(*one, u"AnimSeqName") = name(u"usual");
            r.way = &node(p, u"OurGameAnim.AnimNodeBlendByDirection"), yes(*r.way, u"bForceDirectControl") = true, below(*r.ways.node, *r.way, u"Leaning"), more(*r.ways.node, u"SubTreeInfos"), below(*r.way, animation(p, 1));

            r.train = &thing(p, u"Engine.Actor", { 300, 0, 100 }, 50, 5), r.shape = &make(u"Engine.SkeletalMesh"), r.body = &make(u"Engine.SkeletalMeshComponent");
            Skeleton& bones = p.state.skeletons[r.shape];
            bones.bones = { name(u"base"), name(u"seat") }, bones.parents = { -1, 0 }, bones.rest = { {}, {} };
            vector(*r.body, u"Scale3D") = { 1, 1, 1 }, real(*r.body, u"Scale") = real(*r.body, u"BoundsScale") = 1;
            for (const float up : { 0.0f, 20.0f })
            {
                const Members bone = more(*r.body, u"SpaceBases");
                bone.Get<Quaternion>(u"Rotation") = { 0, 0, 0, 1 }, bone.Get<Vector>(u"Translation") = { 0, 0, up }, bone.Get<float>(u"Scale") = 1;
            }
            in(*r.body, u"Owner") = r.train, yes(*r.body, u"bAttached") = true, Field<Matrix>(machine, *r.body, u"LocalToWorld") = ActorToWorld(machine, *r.train);
            in(*r.body, u"SkeletalMesh") = r.shape; // its bones are where they are put here
            put(*r.train, u"Components", r.body), in(*r.train, u"CollisionComponent") = r.body;

            // It is moved by the film of a sequence in a sequence.
            ScriptObject &graph = make(u"Engine.Sequence"), &below_it = make(u"Engine.Sequence"), &group = make(u"Engine.InterpGroup");
            p.state.levels[0].graphs = { &graph }, r.film = &make(u"Engine.SeqAct_Interp"), r.moves = &make(u"Engine.InterpGroupInst"), r.track = &make(u"Engine.InterpTrackAnimControl"), r.set = &make(u"Engine.AnimSet");
            put(graph, u"SequenceObjects", &make(u"Engine.SequenceOp")), put(graph, u"NestedSequences", &below_it), put(below_it, u"SequenceObjects", &make(u"Engine.SeqAct_Interp")), put(below_it, u"SequenceObjects", r.film);
            put(*r.film, u"GroupInst", r.moves), in(*r.moves, u"Group") = &group, in(*r.moves, u"GroupActor") = r.train, in(*r.track, u"Outer") = &group;
            put(group, u"InterpTracks", &make(u"Engine.InterpTrack")), put(group, u"InterpTracks", r.track), put(group, u"GroupAnimSets", r.set);
            fill(*r.set, u"TrackBoneNames", std::vector<ScriptName>{ name(u"base"), name(u"seat") });
            const Members clip = more(*r.track, u"AnimSeqs");
            clip.Get<ScriptName>(u"AnimSeqName") = name(u"ride"), clip.Get<float>(u"AnimPlayRate") = 1;
            goes(r, { { 0, 0, 0 }, { 30, 0, 0 }, { 90, 0, 0 }, { 180, 0, 0 }, { 300, 0, 0 } });
            named(*r.state, u"TrainBoneName") = name(u"seat"), real(*r.state, u"MaxDeltaVelocity") = 40, real(*r.state, u"DeltaVelocityInterpTime") = 0.25f;
            in(*p.mind, u"PlayerInput") = r.input = &make(u"Engine.PlayerInput");

            r.action = &make(u"SHGame.PawnActionRideEnter"), in(*r.action, u"m_RideActor") = r.train, named(*r.action, u"m_RideActorSocketName") = name(u"seat"), put(*r.action, u"m_AnimSets", &axe_set);
            ScriptObject& usual = *(in(*machine.DefaultObject(kind(of_kind)), u"Mesh") = &make(u"SHGame.SHAnimSkelMeshComponent"));
            vector(usual, u"Translation") = { 0, 0, -40 };
            return r;
        }
        auto on_ride()
        {
            Rider r = rider();
            ask(r.p(), *r.action);
            return r;
        }
        auto place(Rider& r) -> Vector& { return vector(*r.p().person, u"Location"); }
        auto passes(Rider& r, float seconds) { Persons::TickRide(machine, r.p().state, *r.state, seconds); }
        auto solid(Rider& r) { return int(yes(*r.p().person, u"bBlockActors")) + 2 * int(yes(*r.p().person, u"bCollideWorld")); }
        auto leans(Rider& r) -> Vector& { return vector(*r.way, u"InputDirection"); }
        auto takes(Rider& r, ScriptObject& action)
        {
            count(action, u"m_Status") = 0;
            return Persons::RideTakes(machine, r.p().state, *r.state, &action);
        }

        void GettingOn()
        {
            Rider r = rider();
            Person& p = r.p();
            ScriptObject& man = *p.person;
            Expect(ask(p, *r.action) == ActionStatus::Done && now(p) == r.state && plays(*p.body, r.ways, kCenter, 0.2f), "somebody gets on a train");
            Expect(Near(place(r), { 300, 0, 120 }) && in(man, u"Base") == r.train && in(man, u"BaseSkelComponent") == r.body && named(man, u"BaseBoneName") == name(u"seat"), "and stands at its seat");
            Expect(Near(vector(man, u"RelativeLocation"), { 0, 0, 40 }), "with the feet there");
            Expect(vector(man, u"Floor") == Vector{ 0, 0, 1 }, "on its floor");
            Expect(solid(r) == 0 && byte(man, u"Physics") == 0 && in(man, u"CollisionComponent") == p.mesh && held(p, kRiding), "only the body can be hit");
            bool all = true;
            for (int32_t i = 0; i < 3; i++)
                all &= in(*r.ways.plays[size_t(i)], u"AnimSeq") == *reinterpret_cast<ScriptObject**>(list(axe_set, u"Sequences").data) && !at(*r.ways.node, u"SubTreeInfos", i).Get<bool>(u"bClearSeqWhenNotUsed");
            Expect(all && vector(*r.state, u"PawnLocation") == place(r), "with the animations for it");

            // At a point with a name, which is a little away from the bone
            Rider other = rider();
            ScriptObject& point = make(u"Engine.SkeletalMeshSocket");
            named(point, u"SocketName") = name(u"rail"), named(point, u"BoneName") = name(u"seat"), vector(point, u"RelativeLocation") = { 0, 10, 0 }, Field<Rotator>(machine, point, u"RelativeRotation") = { 0, 16384, 0 }, vector(point, u"RelativeScale") = { 1, 1, 1 };
            put(*other.shape, u"Sockets", &point), named(*other.action, u"m_RideActorSocketName") = name(u"rail");
            ask(other.p(), *other.action);
            ScriptObject& one = *other.p().person;
            Expect(Near(place(other), { 300, 10, 120 }) && std::abs(yaw(other.p()) - 16384) <= 1 && named(one, u"BaseBoneName") == name(u"seat") && Near(vector(one, u"RelativeLocation"), { 0, 10, 40 }) && Field<Rotator>(machine, one, u"RelativeRotation").yaw == 16384, "a point has a place and a direction of its own");

            // Without such a bone, or without a name
            for (const char16_t* where : { u"", u"nowhere" })
            {
                Rider plain = rider();
                named(*plain.action, u"m_RideActorSocketName") = name(where);
                const Vector before = place(plain);
                ask(plain.p(), *plain.action);
                Expect(place(plain) == before && in(*plain.p().person, u"Base") == plain.train && !in(*plain.p().person, u"BaseSkelComponent") && vector(*plain.p().person, u"Floor") == Vector{ 0, 0, 1 }, "or where they were");
            }
            Rider lost = rider();
            named(point, u"BoneName") = name(u"nowhere"), put(*lost.shape, u"Sockets", &point), named(*lost.action, u"m_RideActorSocketName") = name(u"rail");
            ask(lost.p(), *lost.action);
            Expect(!in(*lost.p().person, u"BaseSkelComponent") && place(lost).x == 0, "a point at no bone is none");
            Rider none = rider();
            named(*none.ways.node, u"NodeName") = name(u"Other");
            Expect(fails([&] { ask(none.p(), *none.action); }, "nobody can show"), "nobody rides without animations");
            fill(*none.action, u"m_AnimSets", std::vector<ScriptObject*>{}), in(*none.p().body, u"m_ActiveAction") = none.action;
            Expect(fails([&] { Persons::EnterRide(machine, none.p().state, *none.state); }, "without animations"), "in any way");
        }

        void Going()
        {
            Rider r = on_ride();
            Person& p = r.p();
            real(*r.film, u"Position") = 1.5f, passes(r, 0.1f);
            Expect(in(*r.state, u"SeqInterp") == r.film && in(*r.state, u"InterpGroupInst") == r.moves && in(*r.state, u"InterpActor") == r.train && Near(Field<Matrix>(machine, *r.state, u"InterpGroupActorTM").m[3][0], 300), "the film that moves the train");
            Expect(Near(vector(*r.state, u"PreviousVelocity"), { 60, 0, 0 }, 0.01f) && Near(vector(*r.state, u"DeltaVelocity"), { -24, 0, 0 }, 0.01f) && Near(leans(r), { -0.6f, 0, 0 }), "the body stays behind when it starts");
            real(*r.film, u"Position") = 2 + 1.0f / 6, passes(r, 0.1f);
            Expect(Near(vector(*r.state, u"PreviousVelocity"), { 82.5f, 0, 0 }, 0.02f) && Near(leans(r), { -0.585f, 0, 0 }), "or gets faster");
            yaw(p) = 16384, passes(r, 1);
            Expect(Near(leans(r), {}, 0.001f), "but not when it goes on as before");
            vector(*r.state, u"PreviousVelocity") = { 82.5f + 400, 0, 0 }, passes(r, 1);
            Expect(Near(leans(r), { 0, -1, 0 }), "to where the person sees it, and only so far");
            const Vector as_was = leans(r);
            passes(r, 0);
            Expect(leans(r) == as_was && vector(*r.state, u"PawnVelocity") == Vector{}, "nothing happens in no time");
            yes(*r.way, u"bForceDirectControl") = false, vector(*r.state, u"PreviousVelocity") = {}, passes(r, 1);
            Expect(leans(r) == as_was, "nodes that are not led go on by themselves");

            // Around a corner, on a train that looks to the side
            Rider c = rider();
            Field<Rotator>(machine, *c.train, u"Rotation") = { 0, 16384, 0 }, Field<Matrix>(machine, *c.body, u"LocalToWorld") = ActorToWorld(machine, *c.train);
            ask(c.p(), *c.action);
            goes(c, { { 0, 0, 0 }, { 40, 0, 0 }, { 40, 0, 0 }, { 40, 40, 0 }, { 40, 40, 0 } }), at(*c.track, u"AnimSeqs", 0).Get<float>(u"AnimPlayRate") = 3, real(*c.film, u"Position") = 0.5f, passes(c, 1);
            const float half = 60 * std::sqrt(0.5f);
            Expect(Near(vector(*c.state, u"PreviousVelocity"), { -half, half, 0 }, 0.05f), "a corner is gone around");
            goes(c, { { 0, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0 }, { 40, 0, 0 }, { 40, 0, 0 } }), passes(c, 1);
            Expect(Near(vector(*c.state, u"PreviousVelocity"), { 0, 30, 0 }, 0.02f), "from standing it starts straight on");
            const Vector before = vector(*c.state, u"PreviousVelocity");
            const auto stays = [&](const char* what) {
                goes(c, { {}, {}, {}, {}, {} }), passes(c, 1);
                Expect(vector(*c.state, u"PreviousVelocity") == before, what);
            };
            Rider u = on_ride(); // up and to the side, for somebody who looks anywhere
            const Rotator looks = Field<Rotator>(machine, *u.p().person, u"Rotation") = { 3000, 9000, 5000 };
            goes(u, { { 0, 0, 0 }, { 10, 0, 6 }, { 20, 5, 12 }, { 30, 10, 18 }, { 40, 15, 24 } }), at(*u.track, u"AnimSeqs", 0).Get<float>(u"AnimPlayRate") = 3, real(*u.film, u"Position") = 0x1.555556p-2f, passes(u, 1);
            const float fast = std::sqrt(30.0f * 30 + 7.5f * 7.5f + 18 * 18), later = std::sqrt(30.0f * 30 + 15 * 15 + 18 * 18);
            Expect(Near(vector(*u.state, u"PreviousVelocity"), { 30, 7.5f, 18 }, 0.01f) && Near(vector(*u.state, u"DeltaVelocity"), { -30, -7.5f, -18 }, 0.01f), "up and to the side");
            const Matrix sees = Matrix::FromRotationAndOrigin(looks, {});
            const auto seen = [&](const Vector& v) { return Vector{ sees.m[0][0] * v.x + sees.m[0][1] * v.y + sees.m[0][2] * v.z, sees.m[1][0] * v.x + sees.m[1][1] * v.y + sees.m[1][2] * v.z, sees.m[2][0] * v.x + sees.m[2][1] * v.y + sees.m[2][2] * v.z }; };
            Expect(Near(leans(u), seen({ -0.75f, -0.1875f, -0.45f })), "as the person sees it");
            vector(*u.state, u"PreviousVelocity") = { 100, 200, 300 }, passes(u, 1);
            Expect(Near(leans(u), seen({ 1, 1, 1 })), "never further than all the way");
            real(*u.film, u"Position") = 0.5f, passes(u, 1);
            const Vector& middle = vector(*u.state, u"PreviousVelocity");
            Expect(Near(std::sqrt(middle.x * middle.x + middle.y * middle.y + middle.z * middle.z), (fast + later) / 2, 0.02f) && middle.y > 7.5f && middle.y < 15, "between two of those");

            real(*c.film, u"Position") = 5, stays("after the end of the animation nobody leans");
            real(*c.film, u"Position") = 0.5f, at(*c.track, u"AnimSeqs", 0).Get<float>(u"StartTime") = 2, stays("nor before it begins");
            at(*c.track, u"AnimSeqs", 0).Get<float>(u"StartTime") = 0, at(*c.track, u"AnimSeqs", 0).Get<ScriptName>(u"AnimSeqName") = name(u"none"), stays("nor without it");
            at(*c.track, u"AnimSeqs", 0).Get<ScriptName>(u"AnimSeqName") = name(u"ride"), named(*c.state, u"TrainBoneName") = name(u"nowhere"), stays("nor without the bone");
            named(*c.state, u"TrainBoneName") = name(u"seat"), fill(*c.set, u"TrackBoneNames", std::vector<ScriptName>{ name(u"base") }), stays("nor when it does not move");
            fill(*c.set, u"TrackBoneNames", std::vector<ScriptName>{ name(u"base"), name(u"seat") }), yes(*c.body, u"bUseRawData") = true;
            Expect(fails([&] { passes(c, 1); }, "not compressed"), "animations as they were made are not read yet");

            // Leaning by hand, and how fast the person goes
            Rider l = on_ride();
            real(*l.input, u"RawJoyRight") = 1, passes(l, 0.1f);
            Expect(plays(*l.p().body, l.ways, kCenter, 0.2f), "not every ride lets one lean");
            yes(*l.state, u"bEnableDodging") = true, passes(l, 0.1f);
            Expect(plays(*l.p().body, l.ways, kRight, 0.2f), "to the right");
            real(*l.input, u"RawJoyRight") = 0.5f, passes(l, 0.1f);
            Expect(plays(*l.p().body, l.ways, kCenter, 0.2f), "back");
            real(*l.input, u"RawJoyRight") = -0.5f, passes(l, 0.1f);
            Expect(plays(*l.p().body, l.ways, kCenter, 0.2f), "not for a little");
            real(*l.input, u"RawJoyRight") = -0.6f, passes(l, 0.1f);
            Expect(plays(*l.p().body, l.ways, kLeft, 0.2f), "to the left");
            place(l).x += 5, passes(l, 0.1f);
            Expect(Near(vector(*l.state, u"PawnVelocity"), { 50, 0, 0 }, 0.01f) && vector(*l.state, u"PawnLocation") == place(l), "how fast it goes");
        }

        void Leaving()
        {
            Rider r = on_ride();
            Person& p = r.p();
            passes(r, 0.1f);
            ScriptObject &hit = make(u"SHGame.PawnActionDamage"), &again = make(u"SHGame.PawnActionDamage"), &leave = make(u"SHGame.PawnActionRideLeave"), &speech = make(u"SHGame.PawnActionSpeech");
            const auto by = [&](ScriptObject& action) -> ScriptObject*& { return Inside(machine, action, u"m_PawnDamageInfo").Get<ScriptObject*>(u"m_DamageType"); };
            Expect(!takes(r, speech) && status(speech) == ActionStatus::New && IsForbidden(machine, *r.p().mesh, 4096), "riders do what else they can");
            by(hit) = kind(u"SHGame.SHDamageType");
            Expect(takes(r, hit) && status(hit) == ActionStatus::Done && !in(*r.state, u"DamageAction") && !list(*p.arms, u"ActiveChild").count, "blows do not matter here");
            by(hit) = by(again) = kind(u"SHGame.SHDamageType_Stalactite");
            Expect(takes(r, hit) && in(*r.state, u"DamageAction") == &hit && status(hit) != ActionStatus::Done && plays(*p.arms, r.harm, 1, 0.1f), "but what hangs from the roof");
            Expect(takes(r, again) && in(*r.state, u"DamageAction") == &again && status(hit) == ActionStatus::Done, "the last one counts");
            ends(p, *p.arms, r.harm, 0), ends(p, *p.arms, r.ways, 1);
            Expect(in(*r.state, u"DamageAction") == &again, "until another animation ends");
            Persons::RideHearsOfEnd(machine, p.state, *r.state, *p.arms, *r.harm.node, *r.harm.plays[1]);
            Expect(!in(*r.state, u"DamageAction") && status(again) == ActionStatus::Done && top(*p.arms).Get<float>(u"TargetWeight") == 0, "no, that one");
            takes(r, hit);
            Expect(top(*p.arms).Get<float>(u"TargetWeight") == 1, "once more");
            ScriptObject& man = *p.person;
            ask(p, leave);
            Expect(status(leave) == ActionStatus::Done && now(p) == p.stand && yes(*r.state, u"bLeaveTrain") && status(hit) == ActionStatus::Done && top(*p.arms).Get<float>(u"TargetWeight") == 0, "then they get off");
            Expect(solid(r) == 3 && in(man, u"CollisionComponent") == in(man, u"CylinderComponent") && byte(man, u"Physics") == 2 && !held(p, kRiding) && !in(*r.state, u"SeqInterp") && !in(*r.state, u"InterpActor") && !in(*r.state, u"InterpGroupInst"), "and fall to the ground");
            Expect(!in(*r.ways.plays[kLeft], u"AnimSeq"), "without those animations");

            Rider stays = on_ride();
            in(*stays.p().body, u"m_ActiveAction") = &again, count(again, u"m_Status") = 1;
            Persons::LeaveRide(machine, stays.p().state, *stays.state);
            Expect(status(again) == ActionStatus::Done, "what led away from it is done");
            Expect(solid(stays) == 0 && held(stays.p(), kRiding) && in(*stays.ways.plays[kLeft], u"AnimSeq"), "who only does something else still rides");
            named(*stays.harm.node, u"NodeName") = name(u"Other");
            Expect(takes(stays, hit) && status(hit) == ActionStatus::Done && !in(*stays.state, u"DamageAction"), "nothing to show for it");
            Expect(fails([&] { Persons::RideTakes(machine, stays.p().state, *stays.state, nullptr); }, "asked to do nothing"), "nothing is asked");
        }

        // What hangs from the roof, in the way of the head
        void Hitting()
        {
            Rider r = on_ride();
            Person& p = r.p();
            Skeleton& bones = p.state.skeletons[&shape];
            bones.bones = { name(u"Head") };
            const Members bone = more(*p.mesh, u"SpaceBases");
            bone.Get<Quaternion>(u"Rotation") = { 0, 0, 0, 1 }, bone.Get<Vector>(u"Translation") = { 0, 0, 60 }, bone.Get<float>(u"Scale") = 1;
            vector(*p.mesh, u"Scale3D") = { 1, 1, 1 }, real(*p.mesh, u"Scale") = 1;
            ScriptObject& input = told_of_harm(p);
            const auto heard = [&] { return list(input, u"m_OtherRequests").count; };
            const Vector at{ 330, 0, 180 };
            ScriptObject &plain = thing(p, u"Engine.PhysicsVolume", at, 5, 5), &roof = thing(p, u"Engine.PhysicsVolume", at, 5, 5);
            in(plain, u"DamageType") = kind(u"SHGame.SHDamageType"), in(roof, u"DamageType") = kind(u"SHGame.SHDamageType_Stalactite"), count(*machine.DefaultObject(kind(u"SHGame.SHDamageType_Stalactite")), u"Damage") = 23;
            const auto goes_on = [&] { vector(*r.state, u"PawnLocation") = { place(r).x - 30, place(r).y, place(r).z }, passes(r, 0.1f); };
            goes_on();
            Expect(heard() == 0, "not every ride hurts");
            yes(*r.state, u"bEnableDamage") = true, goes_on();
            Expect(heard() == 1 && in(*r.state, u"LastHitVolume") == &roof && yes(*p.person, u"bCollideActors"), "something hits the head");
            if (heard())
            {
                const Members harm = harm_in(input, 0);
                Expect(harm.Get<int32_t>(u"m_Damage") == 23 && harm.Get<ScriptObject*>(u"m_Instigator") == &roof && harm.Get<ScriptObject*>(u"m_DamageType") == in(roof, u"DamageType") && Near(harm.Get<Vector>(u"m_Location"), { 300, 0, 180 }), "which hurts");
            }
            goes_on();
            Expect(heard() == 1, "once");
            in(*r.state, u"LastHitVolume") = nullptr, passes(r, 0.1f);
            Expect(heard() == 1, "who stands there is out of its way");
            // It is as wide as a head, and seen by those too whom nothing else can touch.
            ScriptObject& beside = thing(p, u"Engine.PhysicsVolume", { 330, 14, 200 }, 5, 5);
            in(beside, u"DamageType") = kind(u"SHGame.SHDamageType_Stalactite"), in(*r.state, u"LastHitVolume") = &roof, yes(*p.person, u"bCollideActors") = false, goes_on();
            Expect(heard() == 2 && in(*r.state, u"LastHitVolume") == &beside && !yes(*p.person, u"bCollideActors"), "or a little beside");
            in(*r.state, u"LastHitVolume") = nullptr, bones.bones = { name(u"Foot") }, goes_on();
            Expect(heard() == 2, "nor can those be hit who have no head");
        }

        void Hurting()
        {
            Actor a = able(u"SHGame.AnimStateRide", u"SHGame.PawnActionRideEnter");
            Person& p = *a.p;
            ScriptObject &spec = make(u"SHGame.WeaponSpec"), &weapon = make(u"SHGame.SHInventory_Weapon"), &bare = make(u"SHGame.SHInventory_Weapon"), &hands = make(u"SHGame.Hands"), &enemy = thing(p, u"Engine.Actor", { 0, 100, 42 }, 10, 10);
            ScriptObject* const blow = kind(u"SHGame.SHDamageType");
            in(*p.person, u"m_InventoryController") = &hands, in(weapon, u"m_WeaponSpec") = in(bare, u"m_WeaponSpec") = &spec;
            const Members block = Inside(machine, spec, u"m_15Block");
            const auto hurt = [&](bool blocked, ScriptObject* type, uint8_t side = 0, int32_t much = 10) {
                Persons::HurtPerson(machine, p.state, *p.person, [&](const Members& harm) {
                    harm.Get<int32_t>(u"m_Damage") = much, harm.Get<bool>(u"m_Blocked") = blocked, harm.Get<ScriptObject*>(u"m_DamageType") = type, harm.Get<uint8_t>(u"m_AttackType") = side, harm.Get<ScriptObject*>(u"m_Instigator") = &enemy;
                });
            };
            hurt(false, blow); // whose controller is a player's here, which takes no orders
            ScriptObject& input = told_of_harm(p);
            const auto last = [&] { return harm_in(input, list(input, u"m_OtherRequests").count - 1); };
            const auto side = [&] { return std::pair{ last().Get<uint8_t>(u"m_OriginalAttackType"), last().Get<uint8_t>(u"m_AttackType") }; };
            using Sides = std::pair<uint8_t, uint8_t>;
            hurt(false, blow, 1);
            Expect(list(input, u"m_OtherRequests").count == 1 && side() == Sides{ 1, 3 }, "somebody is hurt from the right");
            vector(enemy, u"Location").y = -100, hurt(false, blow, 2);
            Expect(side() == Sides{ 2, 4 }, "or from the left");
            yaw(p) = 32768, hurt(false, blow, 0);
            Expect(side() == Sides{ 0, 3 }, "as they look");
            hurt(false, blow, 4);
            Expect(side() == Sides{ 4, 4 }, "or as is said");

            const auto shape_of = [&] { return std::tuple{ last().Get<int32_t>(u"m_Damage"), last().Get<bool>(u"m_Blocked"), last().Get<int32_t>(u"m_Reaction"), last().Get<int32_t>(u"m_WearOut"), last().Get<ScriptObject*>(u"m_DamageType") }; };
            using Result = std::tuple<int32_t, bool, int32_t, int32_t, ScriptObject*>;
            bool& can = yes(*machine.DefaultObject(blow), u"CanBeBlocked");
            for (int i = 0; i < 2; i++)
                more(hands, u"m_AttachPoints");
            at(hands, u"m_AttachPoints", 0).Get<ScriptObject*>(u"m_Weapon") = &weapon;
            block.Get<float>(u"m_Reduction") = 0.25f, block.Get<uint8_t>(u"m_Quality") = 1, block.Get<int32_t>(u"m_WearOut") = 7;
            hurt(true, blow);
            Expect(shape_of() == Result{ 10, false, 0, 0, blow }, "a blow that nothing stops");
            can = true, hurt(false, blow);
            Expect(shape_of() == Result{ 10, false, 0, 0, blow }, "or that nobody wards off");
            hurt(true, blow);
            Expect(shape_of() == Result{ 8, true, 0, 7, nullptr }, "a weapon takes a part of it"); // 7.5 and a half
            block.Get<float>(u"m_Reduction") = 2, block.Get<uint8_t>(u"m_Quality") = 2, hurt(true, blow);
            Expect(shape_of() == Result{ 0, true, 1, 7, nullptr }, "or all");
            block.Get<float>(u"m_Reduction") = -1, hurt(true, blow);
            Expect(shape_of() == Result{ 10, true, 1, 7, nullptr }, "or nothing");
            hurt(true, nullptr);
            Expect(shape_of() == Result{ 10, true, 0, 0, nullptr }, "harm of no kind is as it is said");
            at(hands, u"m_AttachPoints", 0).Get<ScriptObject*>(u"m_Weapon") = nullptr, hurt(true, blow);
            Expect(shape_of() == Result{ 10, false, 0, 0, blow }, "with empty hands");
            more(hands, u"m_AttachPoints").Get<ScriptObject*>(u"m_Weapon") = &bare, hurt(true, blow);
            Expect(shape_of() == Result{ 10, true, 1, 7, nullptr }, "but the player has those");
            in(bare, u"m_WeaponSpec") = nullptr;
            Expect(fails([&] { hurt(true, blow); }, "nothing is known of"), "all weapons are known");
            in(*p.person, u"m_InventoryController") = nullptr, hurt(true, blow);
            Expect(shape_of() == Result{ 10, false, 0, 0, blow }, "without hands too");
            can = false;
        }

        void Run() { GettingOn(), Going(), Leaving(), Hitting(), Hurting(); }
    };
}

int main() { return RunTest<Rides>(); }
