// What hands attack with, with people and things made here (no game data): a weapon that is thrown at somebody, and blows. The comparison with the original
// is native/parity/script_test.cpp.

#include "things_people.h"

#include "animation_notes.h"
#include "hand_attacks.h"
#include "blows.h"
#include "bone_meshes.h"
#include "player_turn.h"
#include "scalar_math.h"
#include "weapon_breaks.h"

namespace
{
    struct Attacks : Things
    {
        using Things::Things;

        template <class T>
        void fill(ScriptObject& o, const char16_t* what, const std::vector<T>& with)
        {
            ScriptArray& to = list(o, what);
            ResizeArray(ElementOf(machine, o, what), to, 0), InsertInArray(ElementOf(machine, o, what), to, 0, int32_t(with.size()));
            std::copy(with.begin(), with.end(), reinterpret_cast<T*>(to.data));
        }

        // Somebody at {0, 0} with an axe that is at {0, 0, 60}. Their right hand goes along x in the animation, 300 in the first second and 800 in the next.
        struct Thrower
        {
            Holder h;
            Branch strikes{};
            ScriptObject *axe = nullptr, *action = nullptr, *moves = nullptr;
            Person& p() const { return h.p(); }
        };
        auto swing(Person& p, ScriptObject& plays_it, const std::vector<Vector>& places) // the hand is at each of them, a second apart
        {
            (void)p;
            ScriptObject &sequence = *in(plays_it, u"AnimSeq"), &set = make(u"Engine.AnimSet");
            const Members link = more(set, u"LinkupCache");
            ScriptArray& tracks = link.Get<ScriptArray>(u"BoneToTrackTable");
            InsertInArray(link.ElementOf(u"BoneToTrackTable"), tracks, 0, 2);
            reinterpret_cast<int32_t*>(tracks.data)[0] = 0, reinterpret_cast<int32_t*>(tracks.data)[1] = 1;
            in(sequence, u"Outer") = &set, count(plays_it, u"AnimLinkupIndex") = 0;
            real(sequence, u"SequenceLength") = float(places.size() - 1), count(sequence, u"NumFrames") = int32_t(places.size()), byte(sequence, u"RotationCompressionFormat") = 1;
            Bytes keys;
            const auto add = [&](const Vector& v) {
                for (const float x : { v.x, v.y, v.z })
                    keys.U32(std::bit_cast<uint32_t>(x));
            };
            add({}), add({});
            for (const Vector& v : places)
                add(v);
            fill(sequence, u"CompressedTrackOffsets", std::vector<int32_t>{ 0, 1, 12, 1, 24, int32_t(places.size()), 12, 1 }), fill(sequence, u"CompressedByteStream", keys.data);
        }
        auto thrower()
        {
            Thrower t{ holder() };
            Person& p = t.p();
            p.state.levels[0].object = p.state.current = &make(u"Engine.Object"), byte(*machine.DefaultObject(kind(u"SHGame.SHPickup")), u"Role") = 3, falls.clear();
            Skeleton& bones = p.state.skeletons[t.h.skin];
            bones.bones = { name(u"root"), name(u"RightHand") }, bones.parents = { 0, 0 }, bones.rest = { {}, {} };
            t.strikes = grow(p, *p.body, u"Combat", { u"AttackThrow", u"Other" });
            swing(p, *t.strikes.plays[0], { {}, { 300, 0, 0 }, { 1100, 0, 0 } }), swing(p, *t.strikes.plays[1], { {}, { 0, 0, 50 } });
            PlayOnBranch(machine, p.state, *t.strikes.node, 0, 0, true, true, false);
            real(*t.strikes.plays[0], u"NodeTotalWeight") = 1;
            Field<Matrix>(machine, *p.mesh, u"LocalToWorld") = Matrix::FromRotationAndOrigin({}, { 0, 0, 42 });
            t.action = &make(u"SHGame.PawnActionAttackStandard"), byte(*t.action, u"m_Type") = 2, vector(*t.action, u"m_ThrowProjectileVelocity") = { 100, 20, 3 };
            for (int32_t i = 0; i < 3; i++)
                put(*p.mesh, u"SocketsData", nullptr);
            t.moves = &make(u"SHGame.SHSocketRTimeData"), vector(*t.moves, u"CurrAngVel") = { 100, 200, 300 };
            reinterpret_cast<ScriptObject**>(list(*p.mesh, u"SocketsData").data)[0] = t.moves;
            return t;
        }
        auto new_axe(Person& p) -> ScriptObject&
        {
            ScriptObject &one = weapon(u"axe"), &mesh = *(in(one, u"m_Mesh") = &form(u"SHGame.SHAnimSkelMeshComponent"));
            Skeleton& bones = p.state.skeletons[in(mesh, u"SkeletalMesh")];
            bones.bones = { name(u"root") }, bones.parents = { 0 }, bones.rest = { {} }, bones.details = { { { 0 }, {}, false } };
            in(mesh, u"Outer") = &one, real(mesh, u"Scale") = real(mesh, u"BoundsScale") = 1, vector(mesh, u"Scale3D") = { 1, 1, 1 };
            return one;
        }
        // Throws a new axe. Where to is what `t.action` says.
        void throws(Thrower& t, float time = 1.5f, const Vector& from = { 0, 0, 60 })
        {
            Person& p = t.p();
            t.axe = &new_axe(p), falls.clear();
            TakeInHand(machine, p.state, *t.h.hands, 0, stow(t.h, *t.axe));
            Field<Matrix>(machine, *in(*t.axe, u"m_Mesh"), u"LocalToWorld") = Matrix::FromRotationAndOrigin({ 0, 5000, 0 }, from);
            ThrowWeapon(machine, p.state, *t.h.hands, *t.action, time);
        }
        // Whether what was thrown comes by a place after some time, or what would not have to fall
        auto passes(const Vector& from, const Vector& at, float after)
        {
            const Vector v = falls.at(0).velocity, there{ from.x + v.x * after, from.y + v.y * after, from.z + v.z * after - 375 * after * after };
            if (Near(there, at, 0.3f))
                return true;
            std::printf("      after %f: %f %f %f\n", after, there.x, there.y, there.z);
            return false;
        }

        void Throwing()
        {
            Thrower t = thrower();
            Person& p = t.p();
            const Vector from{ 0, 0, 60 };
            ScriptObject& kept = fresh_cache(p);
            HoldAnimations(machine, p.state, u"axe", 1);
            vector(*t.action, u"m_TargetPosition") = { 480, 360, 100 }; // 600 away, and 40 up
            throws(t);
            const float first = std::sqrt(600.0f * 600 + 40 * 40) / 800;
            Expect(falls.size() == 1 && passes(from, { 480, 360, 100 }, first), "a thing that is thrown comes down where it should, as fast as the hand was");
            ScriptObject& lies = *falls[0].what;
            Expect(in(lies, u"m_Item") == t.axe && in(lies, u"m_Creater") == p.person && Near(vector(lies, u"Location"), from) && std::abs(Field<Rotator>(machine, lies, u"Rotation").yaw - 5000) < 2 && falls[0].fast_for > 0 && Near(falls[0].spin, { 8, 16, 24 }, 0.01f),
                "it flies from where it is, turns as the hand did, and hits what is in its way");
            Expect(!hand(t.h, 0).Get<ScriptObject*>(u"m_Item") && !hand(t.h, 0).Get<ScriptObject*>(u"m_Weapon") && hangs(t.h, *t.axe).empty() && slots(t.h) == 0 && count(*t.axe, u"m_AttachPointIndex") == -1 && holds(kept, u"axe") == 1, "nobody has it any more");
            Expect(byte(last_news(t.h), u"m_Cause") == 4 && !in(last_news(t.h), u"m_Weapon") && count(last_news(t.h), u"m_AttachIndex") == 0 && !yes(last_news(t.h), u"m_ChangeGrasp"), "and the person knows");

            const int32_t told = news(t.h);
            falls.clear(), ThrowWeapon(machine, p.state, *t.h.hands, *t.action, 1.5f);
            t.axe = &weapon(u"axe"), in(*t.axe, u"m_Mesh") = nullptr, hand(t.h, 0).Get<ScriptObject*>(u"m_Weapon") = t.axe, ThrowWeapon(machine, p.state, *t.h.hands, *t.action, 1.5f);
            Expect(falls.empty() && news(t.h) == told, "without a weapon nothing is thrown");
            hand(t.h, 0).Get<ScriptObject*>(u"m_Weapon") = nullptr;

            // How fast the hand is
            const auto usual = [&] { return falls.size() == 1 && Near(falls[0].velocity, { 100, 20, 3 }, 0.001f); };
            throws(t, 0.5f);
            const bool too_far = usual();
            vector(*t.action, u"m_TargetPosition") = { 0, 150, 60 }, throws(t, 0.5f);
            Expect(too_far && passes(from, { 0, 150, 60 }, 0.5f), "a slower hand throws higher, but not too high");
            vector(*t.action, u"m_TargetPosition") = { 480, 360, 100 };
            throws(t, 1.02f); // two of the four hundredths before it are in the first second
            Expect(passes(from, { 480, 360, 100 }, first * 800 / 550), "it is measured over a short time");
            throws(t, 0.02f); // and nothing is before the beginning
            const bool halved = usual();
            vector(*t.action, u"m_TargetPosition") = { 48, 36, 60 }, throws(t, 0.02f);
            Expect(halved && passes(from, { 48, 36, 60 }, 0.4f), "from the beginning on");
            vector(*t.action, u"m_TargetPosition") = { 480, 360, 100 };
            Field<Matrix>(machine, *p.mesh, u"LocalToWorld").m[0][0] = 0.5f, throws(t);
            Expect(passes(from, { 480, 360, 100 }, first * 2), "as large as the person is");
            Field<Matrix>(machine, *p.mesh, u"LocalToWorld") = Matrix::FromRotationAndOrigin({}, { 0, 0, 42 });

            // Who is meant
            ScriptObject& other = thing(p, u"Engine.Actor", { 300, 0, 60 }, 10, 40);
            in(*t.action, u"m_Target") = &other, throws(t);
            Expect(passes(from, { 300, 0, 60 }, 0.375f) && vector(*t.action, u"m_TargetPosition") == Vector{ 300, 0, 60 }, "a target is where it is");
            vector(other, u"Velocity") = { 0, 480, 0 }, throws(t);
            Expect(passes(from, { 300, 281.25f, 60 }, 375.0f / 640), "or will be, nearly"); // see Meet()
            vector(other, u"Velocity") = { -400, 0, 0 }, throws(t);
            Expect(passes(from, { 200, 0, 60 }, 0.25f), "one that comes nearer is met earlier");
            vector(other, u"Velocity") = { 1000, 0, 0 }, throws(t);
            const bool fled = usual();
            vector(other, u"Velocity") = { 800, 0, 0 }, throws(t);
            Expect(fled && usual(), "whoever is faster is not met: it is thrown as usual");
            vector(other, u"Velocity") = { -1000, 0, 0 }, throws(t);
            Expect(passes(from, { 300 - 1000 * (300.0f / 1800), 0, 60 }, 300.0f / 1800), "unless they come nearer");
            vector(other, u"Velocity") = {}, vector(other, u"Location") = { 0, 0, 300 }, throws(t);
            const bool above = usual();
            vector(other, u"Location") = { 100, 0, 300 }, throws(t);
            const bool steep = usual();
            vector(other, u"Location") = from, throws(t);
            Expect(above && steep && usual(), "nor can it go straight up, or nowhere");
            vector(other, u"Location") = { 2000, 1500, 60 }, throws(t); // 2500 away
            Expect(passes(from, { 960, 720, 60 }, 1.5f), "far away only the direction counts");
            vector(other, u"Location") = { 1200, 0, 60 }, throws(t);
            Expect(passes(from, { 1200, 0, 60 }, 1.5f), "from 1200 on");

            // All three directions, of the hand and of the target
            swing(p, *t.strikes.plays[0], { {}, { 480, 360, 0 }, { 480, 360, 0.5f } }), swing(p, *t.strikes.plays[1], { {}, { 0, 0, 0.5f } });
            Field<Matrix>(machine, *p.mesh, u"LocalToWorld").m = { { { 0, 2, 1, 0 }, { 1, 0, 0, 0 }, { 0, 0, 1, 0 }, { 5, 6, 7, 1 } } }; // to { 360, 960, 480 }
            vector(other, u"Location") = { 40, 300, 160 }, vector(other, u"Velocity") = { 0, 0, -300 }, throws(t, 0.5f);
            const float hand_is = std::sqrt(360.0f * 360 + 960 * 960 + 480 * 480), far_off = std::sqrt(40.0f * 40 + 300 * 300 + 100 * 100);
            const auto meets = [&](float along, float speed_of) { return (std::sqrt(4 * far_off * far_off * hand_is * hand_is) - 2 * along) / (2 * (hand_is * hand_is - speed_of * speed_of)); };
            const float falling = -meets(-300.0f * 100 * -1, 300) > 0 ? 0 : meets(300.0f * 100, 300);
            Expect(passes(from, { 40, 300, 160 - 300 * falling }, falling), "whatever way the hand goes, and the target");
            swing(p, *t.strikes.plays[0], { {}, { 300, 0, 0 }, { 1100, 0, 0 } }), swing(p, *t.strikes.plays[1], { {}, { 0, 0, 50 } });
            Field<Matrix>(machine, *p.mesh, u"LocalToWorld") = Matrix::FromRotationAndOrigin({}, { 0, 0, 42 }), vector(other, u"Velocity") = {};

            // Somebody who has a weak spot
            const Holder victim = holder();
            ScriptObject &man = *victim.p().person, &spot = socket(*victim.skin, u"FireAttackWeakSpot", u"root");
            Field<Matrix>(machine, *victim.p().mesh, u"LocalToWorld") = Matrix::FromRotationAndOrigin({}, { 300, 0, 0 });
            vector(spot, u"RelativeLocation") = { 0, 30, 100 }, vector(spot, u"RelativeScale") = { 1, 1, 1 };
            p.state.skeletons[victim.skin] = victim.p().state.skeletons[victim.skin];
            ResizeArray(ElementOf(machine, *victim.p().mesh, u"SpaceBases"), list(*victim.p().mesh, u"SpaceBases"), 1);
            at(*victim.p().mesh, u"SpaceBases", 0).Get<Quaternion>(u"Rotation").w = 1, at(*victim.p().mesh, u"SpaceBases", 0).Get<float>(u"Scale") = 1;
            vector(man, u"Location") = { 300, 0, 42 }, in(*t.action, u"m_Target") = &man, throws(t);
            const float to_spot = std::sqrt(300.0f * 300 + 30 * 30 + 40 * 40) / 800;
            Expect(passes(from, { 300, 30, 100 }, to_spot), "a person is hit where it hurts");
            named(spot, u"SocketName") = name(u"elsewhere"), throws(t);
            Expect(passes(from, { 300, 0, 42 }, std::sqrt(300.0f * 300 + 18 * 18) / 800), "if there is such a place");
            in(*t.action, u"m_Target") = nullptr, vector(*t.action, u"m_TargetPosition") = { 480, 360, 100 };

            // What the hand does is only known while one of its animations plays.
            real(*t.strikes.plays[1], u"NodeTotalWeight") = 2;
            throws(t);
            Expect(passes(from, { 480, 360, 100 }, first), "only the branch that plays counts");
            ScriptObject &mixed = node(p, u"Engine.AnimNodeBlendBase"), &before = at(*t.strikes.node, u"Children", 0).Get<ScriptObject*>(u"Anim") ? *t.strikes.plays[0] : mixed;
            below(mixed, before), below(mixed, *t.strikes.plays[1]), at(*t.strikes.node, u"Children", 0).Get<ScriptObject*>(u"Anim") = &mixed;
            throws(t, 0.5f), vector(*t.action, u"m_TargetPosition") = { 5, 0, 60 };
            const bool slow = usual();
            throws(t, 0.5f);
            Expect(slow && passes(from, { 5, 0, 60 }, 0.1f), "of more than one the one that is seen most");
            at(*t.strikes.node, u"Children", 0).Get<ScriptObject*>(u"Anim") = t.strikes.plays[0], vector(*t.action, u"m_TargetPosition") = { 480, 360, 100 };
            const auto still = [&](const auto& set, const auto& back) {
                set(), throws(t);
                const bool as_usual = usual();
                back();
                return as_usual;
            };
            ScriptObject* const sequence = in(*t.strikes.plays[0], u"AnimSeq");
            Expect(still([&] { in(*t.strikes.plays[0], u"AnimSeq") = nullptr; }, [&] { in(*t.strikes.plays[0], u"AnimSeq") = sequence; }) && still([&] { in(*p.mesh, u"Animations") = nullptr; }, [&] { in(*p.mesh, u"Animations") = p.tree; }) &&
                       still([&] { count(*t.strikes.node, u"ActiveChildIndex") = -1; }, [&] { count(*t.strikes.node, u"ActiveChildIndex") = 0; }) &&
                       still([&] { *reinterpret_cast<ScriptObject**>(list(*t.strikes.node, u"ParentNodes").data) = p.arms; }, [&] { *reinterpret_cast<ScriptObject**>(list(*t.strikes.node, u"ParentNodes").data) = p.body; }),
                "without one it is thrown as usual");
            Expect((throws(t), passes(from, { 480, 360, 100 }, first)), "and with one again");

            // How it is thrown as usual
            in(*p.mesh, u"Animations") = nullptr;
            vector(*t.action, u"m_ThrowProjectileVelocity") = {}, throws(t);
            const bool falls_down = falls.size() == 1 && Near(falls[0].velocity, {}, 0.001f);
            vector(*t.action, u"m_ThrowProjectileVelocity") = { 0, 0.6f, 0.8f }, throws(t);
            Expect(falls_down && Near(falls[0].velocity, { 0, 0.6f, 0.8f }, 0.001f), "however slowly");
            reinterpret_cast<ScriptObject**>(list(*p.mesh, u"SocketsData").data)[0] = nullptr, throws(t);
            Expect(falls[0].spin == Vector{}, "it does not turn if nobody knows how the hand moves");
            reinterpret_cast<ScriptObject**>(list(*p.mesh, u"SocketsData").data)[0] = t.moves;

            // Not everybody hits.
            Inside(machine, *in(*t.axe, u"m_WeaponSpec"), u"m_30Throw").Get<float>(u"m_Dispersion") = 50;
            const float most = std::atan2(50.0f, 100.0f) * 0.5f;
            float left = 0, right = 0, up = 0, down = 0;
            bool as_fast = true, within = true;
            for (int i = 0; i < 200; i++)
            {
                vector(*t.action, u"m_ThrowProjectileVelocity") = { 300, 0, 0 }, throws(t);
                const Vector v = falls[0].velocity;
                const float aside = std::atan2(v.y, v.x), high = std::atan2(v.z, std::hypot(v.x, v.y));
                as_fast = as_fast && std::abs(std::hypot(v.x, v.y, v.z) - 300) < 0.01f, within = within && std::abs(aside) <= most + 0.0001f && std::abs(high) <= most + 0.0001f;
                left = std::min(left, aside), right = std::max(right, aside), down = std::min(down, high), up = std::max(up, high);
            }
            Expect(as_fast && within && left < -0.9f * most && right > 0.9f * most && down < -0.9f * most && up > 0.9f * most, "some throw less well, but not in any direction");
            in(*p.mesh, u"Animations") = p.tree, Inside(machine, *in(*t.axe, u"m_WeaponSpec"), u"m_30Throw").Get<float>(u"m_Dispersion") = 0;
        }

        // An animation says when.
        void Notes()
        {
            Thrower t = thrower();
            Person& p = t.p();
            ScriptObject &note = make(u"SHGame.SHInventoryAnimNotify"), &plays = *t.strikes.plays[0], &sequence = *in(plays, u"AnimSeq");
            vector(*t.action, u"m_TargetPosition") = { 480, 360, 100 }, in(*p.body, u"m_ActiveAction") = t.action, count(*t.action, u"m_Status") = 2;
            const Members when = more(sequence, u"Notifies");
            when.Get<ScriptObject*>(u"Notify") = &note, when.Get<float>(u"Time") = 1.5f, real(note, u"m_Time") = -1;
            const auto hears = [&](int32_t id, uint8_t type) {
                if (!hand(t.h, 0).Get<ScriptObject*>(u"m_Item"))
                    t.axe = &new_axe(p), TakeInHand(machine, p.state, *t.h.hands, 0, stow(t.h, *t.axe)), Field<Matrix>(machine, *in(*t.axe, u"m_Mesh"), u"LocalToWorld") = Matrix::FromRotationAndOrigin({}, { 0, 0, 60 });
                byte(note, u"m_ID") = uint8_t(id), byte(*t.action, u"m_Type") = type, falls.clear(), HearNote(machine, p.state, note, plays);
                return falls.size();
            };
            Expect(hears(6, 1) == 0 && hears(5, 2) == 0 && hears(6, 2) == 1 && passes({ 0, 0, 60 }, { 480, 360, 100 }, std::sqrt(600.0f * 600 + 40 * 40) / 800), "a throw goes off when the animation says so");
            byte(note, u"m_ID") = 7, falls.clear(), HearNote(machine, p.state, note, plays);
            Expect(falls.empty() && !hand(t.h, 0).Get<ScriptObject*>(u"m_Weapon"), "and nothing else happens after it");
        }

        // How a socket moves is found out whenever its mesh moves.
        void Following()
        {
            Holder h = holder();
            Person& p = h.p();
            ScriptObject &mesh = *p.mesh, &hand_of = *slot_of(*h.skin, u"Sockets");
            p.state.skeletons[h.skin].bones = { name(u"root"), name(u"RightHand") }, p.state.skeletons[h.skin].parents = { 0, 0 }, p.state.skeletons[h.skin].rest = { {}, {} };
            ResizeArray(ElementOf(machine, mesh, u"SpaceBases"), list(mesh, u"SpaceBases"), 0), ResizeArray(ElementOf(machine, mesh, u"SpaceBases"), list(mesh, u"SpaceBases"), 2);
            for (int32_t i = 0; i < 2; i++)
                at(mesh, u"SpaceBases", i).Get<Quaternion>(u"Rotation").w = 1, at(mesh, u"SpaceBases", i).Get<float>(u"Scale") = 1;
            at(mesh, u"SpaceBases", 1).Get<Vector>(u"Translation") = { 0, 10, 0 }, vector(hand_of, u"RelativeLocation") = { 0, 0, 3 }, vector(hand_of, u"RelativeScale") = { 1, 1, 1 };
            Field<Matrix>(machine, mesh, u"LocalToWorld") = Matrix::FromRotationAndOrigin({}, { 100, 0, 0 });
            for (int32_t i = 0; i < 3; i++)
                put(mesh, u"SocketsData", nullptr);
            FollowSockets(machine, p.state, mesh, nullptr, true);
            ScriptObject& moves = *slot_of(mesh, u"SocketsData");
            const bool begins = vector(moves, u"CurrPos") == Vector{ 100, 0, 0 } && count(moves, u"BoneIndex") == 1;
            real(*p.info, u"DeltaSeconds") = 0.1f, AfterMeshMoved(machine, p.state, mesh);
            Expect(begins && Near(vector(moves, u"CurrPos"), { 100, 10, 3 }) && Near(vector(moves, u"CurrLinVel"), { 0, 100, 30 }, 0.001f) && Near(vector(moves, u"CurrAngVel"), { 10, 0, 0 }, 0.001f), "a socket that is followed is where its bone is");
            at(mesh, u"SpaceBases", 1).Get<Vector>(u"Translation") = { -4, 10, 0 };
            const auto turned = [&](const Vector& axis, float angle) { return Quaternion{ axis.x * std::sin(angle / 2), axis.y * std::sin(angle / 2), axis.z * std::sin(angle / 2), std::cos(angle / 2) }; };
            Field<Matrix>(machine, mesh, u"LocalToWorld") = ToMatrix(turned({ 0, 0, 1 }, 0.5f), { 0, 0, 0 }), AfterMeshMoved(machine, p.state, mesh);
            const Vector axis_z = vector(moves, u"CurrAngVel");
            real(*p.info, u"DeltaSeconds") = 0.5f, Field<Matrix>(machine, mesh, u"LocalToWorld") = ToMatrix(turned({ 0, 0.6f, 0.8f }, 1), { 0, 0, 0 }), Field<Quaternion>(machine, moves, u"CurrRot") = turned({ 1, 0, 0 }, -1);
            const Vector was = vector(moves, u"CurrPos");
            AfterMeshMoved(machine, p.state, mesh);
            const Vector now_at = vector(moves, u"CurrPos"), speed = vector(moves, u"CurrLinVel"), about = vector(moves, u"CurrAngVel");
            Expect(Near(speed, { (now_at.x - was.x) * 2, (now_at.y - was.y) * 2, (now_at.z - was.z) * 2 }, 0.001f), "how fast it moves");
            // One turn after another: this is the axis of the second one times the first one backwards.
            const float a = std::cos(0.5f), b = std::sin(0.5f);
            const Vector mixed{ a * b, 0.6f * a * b + 0.8f * b * b, 0.8f * a * b - 0.6f * b * b };
            const float length = std::hypot(mixed.x, mixed.y, mixed.z);
            Expect(std::abs(std::abs(axis_z.z) - 10) < 0.001f && std::abs(axis_z.x) < 0.001f && Near({ std::abs(about.x), std::abs(about.y), std::abs(about.z) }, { std::abs(mixed.x) * 2 / length, std::abs(mixed.y) * 2 / length, std::abs(mixed.z) * 2 / length }, 0.001f), "and about what axis it turns");
            p.state.playing = false, vector(moves, u"CurrPos") = {}, AfterMeshMoved(machine, p.state, mesh), p.state.playing = true;
            const bool stays = vector(moves, u"CurrPos") == Vector{};
            slot_of(*h.skin, u"Sockets") = nullptr;
            Expect(stays && fails([&] { AfterMeshMoved(machine, p.state, mesh); }, "does not have"), "nobody follows it outside of the game, or if it is not there");
        }

        // ---- Blows ----

        // Somebody who strikes with their right hand: a second along x, 300 far, then 800 in the next one. Their axe has a handle, an edge that is on a bone of its own, and a tip.
        struct Striker
        {
            Thrower t;
            ScriptObject *blow = nullptr, *model = nullptr, *cache = nullptr, *definition = nullptr, *spec = nullptr;
            Person& p() const { return t.p(); }
        };
        auto segment(ScriptObject& definition, const char16_t* a, const char16_t* b, float extent)
        {
            const Members one = more(definition, u"m_Segments");
            one.Get<ScriptName>(u"m_SocketA") = name(a), one.Get<ScriptName>(u"m_SocketB") = name(b), one.Get<float>(u"m_Extent") = extent;
        }
        auto striker()
        {
            Striker s{ thrower() };
            Person& p = s.p();
            fresh_cache(p), s.cache = p.state.blows = &make(u"SHGame.MeleeAttackCache");
            count(*s.cache, u"m_OptimalCachedWeapons") = count(*s.cache, u"m_OptimalCachedAnimations") = 8;
            s.blow = hand(s.t.h, 0).Get<ScriptObject*>(u"m_AttackM"), s.model = in(*s.blow, u"m_DmgModel"), in(*s.blow, u"m_Pawn") = p.person;
            s.t.axe = &new_axe(p), s.spec = in(*s.t.axe, u"m_WeaponSpec");
            ScriptObject& skin = *in(*in(*s.t.axe, u"m_Mesh"), u"SkeletalMesh");
            Skeleton& bones = p.state.skeletons[&skin];
            bones.bones = { name(u"root"), name(u"Blade") }, bones.parents = { 0, 0 }, bones.rest = { { {}, { 1, 0, 0 } }, { {}, { 0, 20, 0 } } };
            vector(socket(skin, u"Edge", u"Blade"), u"RelativeLocation") = { 0, 0, 5 }, vector(socket(skin, u"Handle", u"root"), u"RelativeLocation") = { 0, 2, 0 }, vector(socket(skin, u"Tip", u"root"), u"RelativeLocation") = { 0, 0, 40 };
            ScriptObject& says = socket(skin, u"Says", u"root", u"SHGame.SHSkeletalMeshDataSocket");
            put(says, u"SocketData", &make(u"Engine.Actor")), put(says, u"SocketData", s.definition = &make(u"SHGame.SocketData_WeaponDamageModel"));
            segment(*s.definition, u"Edge", u"Handle", 3), segment(*s.definition, u"Handle", u"Tip", 4);
            const Members strikes = Inside(machine, *s.spec, u"m_30Melee");
            strikes.Get<float>(u"m_DamageCoef") = 2.5f, strikes.Get<ScriptObject*>(u"m_DamageType") = kind(u"SHGame.SHDamageType"), count(*machine.DefaultObject(kind(u"SHGame.SHDamageType")), u"HitReaction") = 7;
            count(*machine.DefaultObject(kind(u"SHGame.SHDamageType_Stalactite")), u"HitReaction") = 9;
            vector(*slot_of(*s.t.h.skin, u"Sockets"), u"RelativeLocation") = { 0, 0, 10 };
            named(*s.t.strikes.plays[0], u"AnimSeqName") = name(u"strike"), real(*in(*s.t.strikes.plays[0], u"AnimSeq"), u"RateScale") = 1.5f;
            return s;
        }
        void takes(Striker& s) { TakeInHand(machine, s.p().state, *s.t.h.hands, 0, stow(s.t.h, *s.t.axe)); }
        // Notes about things in an animation: which one, and when
        void marks(ScriptObject& sequence, std::initializer_list<std::pair<int, float>> all)
        {
            ResizeArray(ElementOf(machine, sequence, u"Notifies"), list(sequence, u"Notifies"), 0);
            more(sequence, u"Notifies"), more(sequence, u"Notifies").Get<ScriptObject*>(u"Notify") = &make(u"SHGame.SHAnimNotify_Pawn"); // others
            for (const auto& [id, time] : all)
            {
                const Members one = more(sequence, u"Notifies");
                ScriptObject& note = *(one.Get<ScriptObject*>(u"Notify") = &make(u"SHGame.SHInventoryAnimNotify"));
                byte(note, u"m_ID") = uint8_t(id), one.Get<float>(u"Time") = time;
            }
        }
        auto places(ScriptObject& o, const char16_t* what) -> const Vector* { return reinterpret_cast<const Vector*>(list(o, what).data); }
        auto refs(ScriptObject& record) -> int32_t& { return count(record, u"m_RefCount"); }

        void FormsOfWeapons()
        {
            Striker s = striker();
            takes(s);
            ScriptObject& form = *in(*s.model, u"m_WpnCacheRec");
            const auto shape = [&](ScriptObject& of) { return Inside(machine, of, u"m_DmgModel"); };
            const auto node = [&](ScriptObject& of, int32_t i, const char16_t* at_socket, int32_t socket_index, int32_t bone) {
                const Members one = shape(of).InList(u"m_Nodes", i);
                return one.Get<ScriptName>(u"m_SocketName") == name(at_socket) && one.Get<int32_t>(u"m_SocketIndex") == socket_index && one.Get<int32_t>(u"m_BoneIndex") == bone;
            };
            const auto goes = [&](ScriptObject& of, int32_t i, int32_t a, int32_t b, float extent) {
                const Members one = shape(of).InList(u"m_Segments", i);
                return one.Get<int32_t>(u"m_NodeA") == a && one.Get<int32_t>(u"m_NodeB") == b && one.Get<float>(u"m_Extent") == extent;
            };
            const auto nodes = [&](ScriptObject& of) { return shape(of).Get<ScriptArray>(u"m_Nodes").count; };
            Expect(refs(form) == 1 && in(form, u"Outer") == s.cache && in(form, u"m_WpnModel") == in(*in(*s.t.axe, u"m_Mesh"), u"SkeletalMesh") && nodes(form) == 5 && node(form, 0, u"Edge", 0, 1) && node(form, 1, u"Handle", 1, 0) &&
                       node(form, 2, u"Tip", 2, 0) && node(form, 3, u"None", -1, -1) && node(form, 4, u"None", -1, -1),
                   "a weapon has points where its sockets are");
            Expect(shape(form).Get<ScriptArray>(u"m_Segments").count == 3 && goes(form, 0, 1, 0, 3) && goes(form, 1, 1, 2, 4) && goes(form, 2, 3, 4, 2) && shape(form).Get<float>(u"m_MinSegExtent") == 3, "and what is between them goes away from the hand");
            Expect(list(*s.model, u"m_NData").count == 5 && list(*s.model, u"m_SData").count == 3, "there is room for each");

            EngineState& state = s.p().state;
            ScriptObject &mesh = *in(*s.t.axe, u"m_Mesh"), &skin = *in(mesh, u"SkeletalMesh");
            Expect(&FormOf(machine, state, mesh, {}) == &form && refs(form) == 2, "it is found out once");
            ScriptObject& named_one = FormOf(machine, state, mesh, name(u"Says"));
            Expect(&named_one != &form && nodes(named_one) == 5 && refs(named_one) == 1, "a socket may be named");
            ScriptObject& other = FormOf(machine, state, mesh, name(u"Tip"));
            Expect(nodes(other) == 0 && nodes(FormOf(machine, state, mesh, name(u"Nowhere"))) == 0 && in(other, u"m_WpnModel") == &skin && shape(other).Get<float>(u"m_MinSegExtent") == 1.0e6f, "one that says nothing gives no form");
            segment(*s.definition, u"Tip", u"Missing", 1);
            Expect(nodes(FormOf(machine, state, mesh, name(u"Says"))) == 0, "nor does one with a point that is not there");
            list(*s.definition, u"m_Segments").count = 0;
            Expect(nodes(FormOf(machine, state, mesh, name(u"Says"))) == 0, "or without anything between");
            segment(*s.definition, u"Handle", u"Tip", 3), segment(*s.definition, u"Handle", u"Tip", 2.8f);
            Expect(shape(FormOf(machine, state, mesh, name(u"Says"))).Get<float>(u"m_MinSegExtent") == 2.8f, "the thinnest part counts");
            list(*s.definition, u"m_Segments").count = 0, segment(*s.definition, u"Tip", u"Tip", 1);

            // One that nobody uses makes room
            const ScriptArray& known = list(*s.cache, u"m_WpnRecords");
            const int32_t before = known.count;
            count(*s.cache, u"m_OptimalCachedWeapons") = before;
            FormOf(machine, state, mesh, name(u"Says"));
            const bool grows = known.count == before + 1;
            ScriptObject &motion = make(u"SHGame.MeleeAttackCache_AnimRecord"), &of_form = make(u"SHGame.MeleeAttackCache_AnimRecord");
            in(motion, u"m_WpnRecord") = &named_one, in(of_form, u"m_WpnRecord") = &form, put(*s.cache, u"m_AnmRecords", &motion), put(*s.cache, u"m_AnmRecords", &of_form);
            refs(named_one) = 0, refs(form) = 0;
            ScriptObject& again = FormOf(machine, state, mesh, name(u"Says"));
            Expect(grows && known.count == before + 1 && &again == &named_one && refs(again) == 1 && nodes(again) == 3 && goes(again, 0, 0, 0, 1) && !in(motion, u"m_WpnRecord") && in(of_form, u"m_WpnRecord") == &form, "the last one that nobody uses is used again");
            refs(form) = 1, in(other, u"m_WpnModel") = nullptr;
            Expect(&FormOf(machine, state, mesh, name(u"Says")) == &other, "or one of nothing");
        }

        void Blows()
        {
            Striker s = striker();
            Person& p = s.p();
            takes(s);
            ScriptObject &plays = *s.t.strikes.plays[0], &sequence = *in(plays, u"AnimSeq"), &form = *in(*s.model, u"m_WpnCacheRec"), &action = *s.t.action;
            marks(sequence, { { 19, 0.1f }, { 15, 0.5f }, { 17, 0.6f }, { 16, 1.25f }, { 18, 1.3f }, { 17, 1.5f } });
            reinterpret_cast<uint8_t*>(list(sequence, u"CompressedByteStream").data)[1] = 0;
            const Vector me = vector(*p.person, u"Location");
            const auto begins = [&](float now, float noted, ScriptObject* harm = nullptr) { BeginBlow(machine, p.state, *s.blow, &action, plays, now, noted, harm); };
            vector(*p.person, u"m_MeleeAttackTargetEnum_Center") = me, real(*p.person, u"m_MeleeAttackTargetEnum_Radius") = 200, real(*s.blow, u"m_TargetsEnumSqrRad") = 10000;
            ResizeArray(ElementOf(machine, *s.blow, u"m_DbgHits"), list(*s.blow, u"m_DbgHits"), 2), yes(*s.blow, u"m_StopOnHit") = true, count(*s.blow, u"m_DbgActorChecksNum") = 5;

            begins(0.55f, 0.5f);
            Expect(in(*s.blow, u"m_AttackAction") == &action && yes(*s.blow, u"m_TestLevel") && yes(*s.blow, u"m_FirstHit") && yes(*s.blow, u"m_ApplyWearOut") && !yes(*s.blow, u"m_StopOnHit") && list(*s.blow, u"m_DbgHits").count == 0 && count(*s.blow, u"m_DbgActorChecksNum") == 0,
                   "a blow begins");
            Expect(real(*s.blow, u"m_DmgCoef") == 2.5f && in(*s.blow, u"m_DmgType") == kind(u"SHGame.SHDamageType") && count(*s.blow, u"m_HitReaction") == 7 && count(*s.blow, u"m_DbgSegNum") == 2, "with what its weapon does");

            ScriptObject& motion = *in(*s.model, u"m_AnimCacheRec");
            const Members data = Inside(machine, motion, u"m_AnimData");
            Expect(in(motion, u"Outer") == s.cache && in(motion, u"m_PawnMesh") == s.t.h.skin && named(motion, u"m_AnimName") == name(u"strike") && named(motion, u"m_SocketName") == name(u"RightHand") && in(motion, u"m_WpnRecord") == &form && refs(motion) == 1 &&
                       data.Get<float>(u"m_Rate") == 1.5f && data.Get<ScriptArray>(u"m_Parts").count == 2,
                   "its animation is found out");
            const Members first = data.InList(u"m_Parts", 0), second = data.InList(u"m_Parts", 1);
            Expect(first.Get<uint8_t>(u"m_Type") == 3 && first.Get<float>(u"m_STime") == 0.5f && first.Get<float>(u"m_ETime") == 0.6f && second.Get<uint8_t>(u"m_Type") == 4 && second.Get<float>(u"m_STime") == 1.25f && second.Get<float>(u"m_ETime") == 1.5f,
                   "from one note to the next of the same hand");
            bool all = std::abs(second.Get<ScriptArray>(u"m_Samples").count - 20) <= 1 && first.Get<ScriptArray>(u"m_Samples").count >= 8;
            for (int32_t i = 0; i < 20 && all; i++)
            {
                const Members one = second.InList(u"m_Samples", i);
                const float x = 300 + 800 * (0.25f + 0.0125f * float(i)), z = 42 + 10 - me.z;
                all = std::abs(one.Get<float>(u"m_Time") - 1.25f - 0.0125f * float(i)) < 1.0e-5f && Near(one.Get<Vector>(u"m_BasePos"), { x, 0, z }, 0.01f) && std::abs(one.Get<Quaternion>(u"m_BaseRot").w) > 0.999f && one.Get<ScriptArray>(u"m_Pos").count == 3;
                const Vector* const at_points = reinterpret_cast<const Vector*>(one.Get<ScriptArray>(u"m_Pos").data);
                all = all && Near(at_points[0], { x + 1, 20, z + 5 }, 0.01f) && Near(at_points[1], { x + 1, 2, z }, 0.01f) && Near(at_points[2], { x + 1, 0, z + 40 }, 0.01f);
            }
            Expect(all, "eighty times a second, seen by whoever strikes");
            const auto stands = [&](float x) {
                const Members one = at(*s.model, u"m_NData", 0), last = at(*s.model, u"m_NData", 2);
                return Near(one.Get<Vector>(u"m_Pos"), { x + 1, 20, 57 }, 0.02f) && Near(last.Get<Vector>(u"m_Pos"), { x + 1, 0, 92 }, 0.02f) && at(*s.model, u"m_NData", 3).Get<Vector>(u"m_Pos") == Vector{};
            };
            Expect(stands(165) && count(*s.model, u"m_CurrPart") == 0 && real(*s.model, u"m_PrevTime") == 0.55f && real(*s.model, u"m_CurrTime") == 0.55f && list(*s.model, u"m_DbgTrailsN").count == 3 && Near(places(*s.model, u"m_DbgTrailsN")[1], { 166, 2, 52 }, 0.02f),
                   "the weapon is where the animation has it");

            // Another one while it goes on changes nothing
            real(*s.blow, u"m_DmgCoef") = 1, begins(1.3f, 1.3f);
            Expect(real(*s.blow, u"m_DmgCoef") == 1 && count(*s.model, u"m_CurrPart") == 0, "one blow at a time");
            in(action, u"m_Target") = p.person, more(*s.blow, u"m_Targets");
            EndBlow(machine, *s.blow);
            Expect(!in(*s.blow, u"m_AttackAction") && !in(action, u"m_Target") && list(*s.blow, u"m_Targets").count == 0 && refs(motion) == 0 && !in(*s.model, u"m_AnimCacheRec") && in(*s.model, u"m_AnimNodeSeq") == &plays && list(*s.model, u"m_DbgTrailsN").count == 6 &&
                       !yes(*s.model, u"m_DbgDrawTrails"),
                   "it ends");
            in(action, u"m_Target") = p.person, EndBlow(machine, *s.blow);
            Expect(in(action, u"m_Target") == p.person && list(*s.model, u"m_DbgTrailsN").count == 6, "once");

            const auto next = [&](float now, float noted, ScriptObject* harm = nullptr) { EndBlow(machine, *s.blow), begins(now, noted, harm); return in(*s.blow, u"m_AttackAction") != nullptr; };
            Expect(next(1.3f, 1.25f, kind(u"SHGame.SHDamageType_Stalactite")) && count(*s.blow, u"m_HitReaction") == 9 && count(*s.model, u"m_CurrPart") == 1 && count(*s.model, u"m_CurrSample") >= 3 && stands(540) && in(*s.model, u"m_AnimCacheRec") == &motion && refs(motion) == 1 &&
                       list(*s.cache, u"m_AnmRecords").count == 1 && list(*s.model, u"m_DbgTrailsN").count == 3,
                   "the second time it is known");
            more(*s.model, u"m_DbgTrailsS"), EndBlow(machine, *s.blow);
            Expect(yes(*s.model, u"m_DbgDrawTrails"), "it leaves a trail");
            Expect(next(1.3f, 1.25f) && !yes(*s.model, u"m_DbgDrawTrails"), "a new blow has no trail yet");
            Expect(next(1.7f, 1.5f) && stands(300 + 800 * 0.4875f) && next(1.0f, 1.25f) && stands(500) && count(*s.model, u"m_CurrSample") == 0, "before and after the notes the weapon stays where it was");
            Expect(!next(0.7f, 0.7f) && count(*s.model, u"m_CurrPart") == -1, "outside of them there is no blow");

            // A point on the body, and where the weapon is held
            ScriptObject& mesh = *p.mesh;
            ResizeArray(ElementOf(machine, mesh, u"SpaceBases"), list(mesh, u"SpaceBases"), 0), ResizeArray(ElementOf(machine, mesh, u"SpaceBases"), list(mesh, u"SpaceBases"), 2);
            for (int32_t i = 0; i < 2; i++)
                at(mesh, u"SpaceBases", i).Get<Quaternion>(u"Rotation").w = 1, at(mesh, u"SpaceBases", i).Get<float>(u"Scale") = 1;
            at(mesh, u"SpaceBases", 1).Get<Vector>(u"Translation") = { 0, 10, 0 }, vector(*slot_of(*s.t.h.skin, u"Sockets"), u"RelativeScale") = { 1, 1, 1 };
            yes(*s.model, u"m_AddSpecSeg") = true, named(*s.model, u"m_SocketNameSpec") = name(u"RightHand");
            Expect(next(1.3f, 1.25f) && stands(540) == false && Near(at(*s.model, u"m_NData", 3).Get<Vector>(u"m_Pos"), { 0, 10, 52 }, 0.02f) && Near(at(*s.model, u"m_NData", 4).Get<Vector>(u"m_Pos"), { 540, 0, 52 }, 0.02f) && count(*s.blow, u"m_DbgSegNum") == 3 && list(*s.model, u"m_DbgTrailsN").count == 5,
                   "with a segment more, from the body to the weapon");
            named(*s.model, u"m_SocketNameSpec") = name(u"Nowhere");
            Expect(fails([&] { next(1.3f, 1.25f); }, "does not have"), "if there is such a point");
            yes(*s.model, u"m_AddSpecSeg") = false;

            // Notes that do not go together
            in(*s.blow, u"m_AttackAction") = nullptr;
            named(plays, u"AnimSeqName") = name(u"odd"), marks(sequence, { { 15, 0.5f }, { 16, 0.55f }, { 17, 0.6f } });
            const bool twice = !next(0.5f, 0.5f);
            named(plays, u"AnimSeqName") = name(u"odd2"), marks(sequence, { { 17, 0.5f } });
            const bool never = !next(0.5f, 0.5f);
            named(plays, u"AnimSeqName") = name(u"odd3"), marks(sequence, { { 15, 0.5f }, { 17, 0.5f } });
            const bool at_once = !next(0.5f, 0.5f);
            named(plays, u"AnimSeqName") = name(u"odd4"), marks(sequence, { { 19, 0.5f }, { 21, 0.6f } });
            Expect(twice && never && at_once && !next(0.5f, 0.5f) && list(*s.cache, u"m_AnmRecords").count == 5, "an animation without a blow has none");

            // Only so many are kept
            count(*s.cache, u"m_OptimalCachedAnimations") = 5, refs(form) = 1;
            for (int32_t i = 0; i < 5; i++)
                refs(*slot_of(*s.cache, u"m_AnmRecords", i)) = i != 2;
            ScriptObject& third = *slot_of(*s.cache, u"m_AnmRecords", 2);
            named(plays, u"AnimSeqName") = name(u"new"), marks(sequence, { { 15, 0.5f }, { 17, 0.6f } });
            Expect(next(0.5f, 0.5f) && in(*s.model, u"m_AnimCacheRec") == &third && named(third, u"m_AnimName") == name(u"new") && list(*s.cache, u"m_AnmRecords").count == 5 && Inside(machine, third, u"m_AnimData").Get<ScriptArray>(u"m_Parts").count == 1, "one that nobody uses makes room");

            // Without a weapon, or without its form
            in(*s.model, u"m_WpnCacheRec") = nullptr;
            const bool none = !next(0.5f, 0.5f);
            in(*s.blow, u"m_Weapon") = nullptr, count(action, u"m_Status") = 2;
            Expect(none && !next(0.5f, 0.5f) && status(action) == ActionStatus::Failed, "without a weapon the attack fails");
        }

        // The person's own hand strikes.
        void Fists()
        {
            Striker s = striker();
            Person& p = s.p();
            in(*s.t.axe, u"m_Mesh") = nullptr;
            ScriptObject &skin = *s.t.h.skin, &plays = *s.t.strikes.plays[0];
            ScriptObject& says = *(slot_of(skin, u"Sockets") = &make(u"SHGame.SHSkeletalMeshDataSocket"));
            named(says, u"SocketName") = named(says, u"BoneName") = name(u"RightHand"), vector(says, u"RelativeLocation") = { 0, 0, 10 }, put(says, u"SocketData", s.definition);
            named(*slot_of(skin, u"Sockets", 2), u"BoneName") = name(u"root"), vector(*slot_of(skin, u"Sockets", 2), u"RelativeLocation") = { 7, 0, 0 };
            ResizeArray(ElementOf(machine, *s.definition, u"m_Segments"), list(*s.definition, u"m_Segments"), 0), segment(*s.definition, u"RightHand", u"Belt", 6);
            real(*p.person, u"m_MeleeAttack_SamplingAccuracy") = 5, marks(*in(plays, u"AnimSeq"), { { 15, 0.5f }, { 17, 0.6f } });
            takes(s);
            real(*in(plays, u"AnimSeq"), u"RateScale") = 2;
            BeginBlow(machine, p.state, *s.blow, s.t.action, plays, 0.55f, 0.5f, nullptr);
            Expect(in(*s.blow, u"m_AttackAction") == s.t.action && Near(at(*s.model, u"m_NData", 0).Get<Vector>(u"m_Pos"), { 165, 0, 52 }, 0.02f) && Near(at(*s.model, u"m_NData", 1).Get<Vector>(u"m_Pos"), { 7, 0, 42 }, 0.02f) &&
                       Inside(machine, *in(*s.model, u"m_AnimCacheRec"), u"m_AnimData").Get<float>(u"m_Rate") == 2,
                   "a hand strikes as a weapon does");
        }

        void Targets()
        {
            Striker s = striker();
            Person& p = s.p();
            takes(s);
            ScriptObject &plays = *s.t.strikes.plays[0], &blow = *s.blow;
            marks(*in(plays, u"AnimSeq"), { { 15, 0.5f }, { 17, 0.6f } });
            vector(*p.person, u"m_MeleeAttackTargetEnum_Center") = { 0, 0, 42 }, real(*p.person, u"m_MeleeAttackTargetEnum_Radius") = 200, real(blow, u"m_TargetsEnumSqrRad") = 10000;
            const auto wears = [&](const char16_t* cls, float how) {
                const Members one = more(blow, u"m_TargetsDef");
                one.Get<ScriptObject*>(u"m_Class") = cls ? kind(cls) : nullptr, one.Get<float>(u"m_WearOutCoef") = how;
            };
            const auto strikes = [&] { EndBlow(machine, blow), BeginBlow(machine, p.state, blow, s.t.action, plays, 0.5f, 0.5f, nullptr); return list(blow, u"m_Targets").count; };
            const auto is = [&](int32_t i, ScriptObject& actor, ScriptObject* component, float squared, float wear) {
                const Members one = at(blow, u"m_Targets", i);
                return one.Get<ScriptObject*>(u"m_Actor") == &actor && one.Get<ScriptObject*>(u"m_Component") == component && std::abs(one.Get<float>(u"m_Dist") - squared) < 0.5f && one.Get<float>(u"m_WearOutCoef") == wear && one.Get<int32_t>(u"m_Flags") == 0;
            };
            ScriptObject &somebody = thing(p, u"SHGame.SHPawn", { 30, 40, 30 }, 10, 40), &box = thing(p, u"Engine.Actor", { 0, 90, 42 }, 20, 20), &wall = thing(p, u"Engine.StaticMeshCollectionActor", { -60, 0, 42 }, 15, 10);
            byte(box, u"CollisionType") = 2;
            Expect(strikes() == 0, "nobody is meant");
            wears(u"SHGame.SHPawn", 0.5f), wears(u"Engine.StaticMeshCollectionActor", 0.75f);
            Expect(strikes() == 2 && is(0, wall, in(wall, u"CollisionComponent"), 45 * 45, 0.75f) && is(1, somebody, nullptr, 900 + 1600 + 144, 0.5f) && count(blow, u"m_DbgTargetsNum") == 2, "whoever is meant is a target, the nearest first");
            wears(nullptr, 0.25f), wears(u"SHGame.SHPawn", 1);
            ScriptObject& its = *in(box, u"CollisionComponent");
            const auto anew = [&] { EndBlow(machine, blow), more(blow, u"m_Targets"), BeginBlow(machine, p.state, blow, s.t.action, plays, 0.5f, 0.5f, nullptr); return list(blow, u"m_Targets").count; };
            Expect(anew() == 3, "those of another blow are forgotten");
            Expect(strikes() == 3 && is(2, box, &its, 70 * 70, 0.25f) && is(1, somebody, nullptr, 2644, 0.5f), "by the first kind that fits, and by the nearest side of a box");
            byte(box, u"CollisionType") = 3;
            const bool weapons = strikes() == 3;
            byte(box, u"CollisionType") = 4;
            const bool others = strikes() == 2;
            byte(box, u"CollisionType") = 2, yes(box, u"bCollideActors") = false;
            const bool passes_through = strikes() == 2;
            yes(box, u"bCollideActors") = true, in(box, u"CollisionComponent") = nullptr;
            const bool of_nothing = strikes() == 2;
            in(box, u"CollisionComponent") = &its, yes(box, u"bPendingDelete") = true;
            Expect(weapons && others && passes_through && of_nothing && strikes() == 2, "it has to be there, and to stop weapons");
            yes(box, u"bPendingDelete") = false, yes(*in(wall, u"CollisionComponent"), u"CollideActors") = false;
            const bool open = strikes() == 2;
            yes(*in(wall, u"CollisionComponent"), u"CollideActors") = true, put(wall, u"Components", in(wall, u"CollisionComponent")), put(wall, u"Components", nullptr);
            const bool both = strikes() == 4;
            ResizeArray(ElementOf(machine, wall, u"Components"), list(wall, u"Components"), 1);
            Expect(open && both, "each part of a wall that stops somebody is one");
            real(blow, u"m_TargetsEnumSqrRad") = 2644.5f;
            const bool near_ones = strikes() == 2;
            real(blow, u"m_TargetsEnumSqrRad") = 10000, real(*p.person, u"m_MeleeAttackTargetEnum_Radius") = 69;
            const bool reached = strikes() == 2;
            real(*p.person, u"m_MeleeAttackTargetEnum_Radius") = 71;
            Expect(near_ones && reached && strikes() == 3, "no farther than the person reaches");

            // Many
            real(*p.person, u"m_MeleeAttackTargetEnum_Radius") = 100;
            for (int32_t i = 0; i < 17; i++)
                byte(thing(p, u"Engine.Actor", { float(20 + (i * 7) % 17 * 3), 0, 42 }, 1, 1), u"CollisionType") = 2;
            bool sorted = strikes() == 20;
            for (int32_t i = 1; i < list(blow, u"m_Targets").count; i++)
                sorted &= at(blow, u"m_Targets", i - 1).Get<float>(u"m_Dist") <= at(blow, u"m_Targets", i).Get<float>(u"m_Dist");
            Expect(sorted, "many are sorted too");
        }

        // As the animation says
        void NotesOfBlows()
        {
            Striker s = striker();
            Person& p = s.p();
            takes(s);
            ScriptObject &plays = *s.t.strikes.plays[0], &sequence = *in(plays, u"AnimSeq");
            in(*p.body, u"m_ActiveAction") = s.t.action, count(*s.t.action, u"m_Status") = 2, byte(*s.t.action, u"m_Type") = 1;
            marks(sequence, { { 15, 0.5f }, { 17, 0.6f } });
            ScriptObject &begin = *at(sequence, u"Notifies", 2).Get<ScriptObject*>(u"Notify"), &end = *at(sequence, u"Notifies", 3).Get<ScriptObject*>(u"Notify");
            real(begin, u"m_Time") = real(end, u"m_Time") = -1, in(begin, u"m_DmgType") = kind(u"SHGame.SHDamageType_Stalactite");
            real(plays, u"CurrentTime") = 0.51f, real(plays, u"CurrentMoveDelta") = 0.04f, HearNote(machine, p.state, begin, plays);
            Expect(in(*s.blow, u"m_AttackAction") == s.t.action && count(*s.blow, u"m_HitReaction") == 9 && std::abs(real(*s.model, u"m_CurrTime") - 0.55f) < 1.0e-6f && real(begin, u"m_Time") == 0.5f, "a blow begins when the animation says so");
            HearNote(machine, p.state, end, plays);
            Expect(!in(*s.blow, u"m_AttackAction"), "and ends when it says so");
        }

        // ---- What a blow hits ----

        // Somebody whose axe goes along x from 30 to 270 while the animation gets from 0.1 to 0.9; its handle is 2 beside the middle and its edge 20, 52 and 57 high, its tip is 92 high
        struct Hitter
        {
            Striker s;
            ScriptObject *plays = nullptr, *power = nullptr;
            Broken left{};
            Person& p() const { return s.p(); }
        };
        int shakes = 0; // of the player's controller
        auto hitter()
        {
            Hitter h{ striker() };
            Striker& s = h.s;
            Person& p = s.p();
            takes(s);
            h.plays = s.t.strikes.plays[0], marks(*in(*h.plays, u"AnimSeq"), { { 15, 0.1f }, { 17, 0.9f } });
            in(*p.person, u"Mesh") = p.mesh, real(*p.person, u"EyeHeight") = 30, real(*p.mesh, u"GlobalAnimRateScale") = 1, real(*h.plays, u"Rate") = 1, real(*in(*h.plays, u"AnimSeq"), u"RateScale") = 1;
            real(*s.model, u"m_HitAccuracy") = 7, real(*s.blow, u"m_PowerAttackThreshold") = 0.6f, in(*s.blow, u"m_FFWaveform") = &make(u"Engine.Object");
            h.power = Inside(machine, *s.spec, u"m_10Basic").Get<ScriptObject*>(u"m_Definition");
            const auto power = [&](const char16_t* which, int32_t harm, int32_t wear) {
                const Members one = Inside(machine, *h.power, u"m_XMelee").Inside(which);
                one.Get<int32_t>(u"m_HitDamage") = harm, one.Get<int32_t>(u"m_WearOut") = wear;
            };
            power(u"m_Attack", 11, 4), power(u"m_PowerAttack", 20, 10), count(*h.power, u"m_Durability") = 100, real(*s.t.axe, u"m_Durability") = 90, byte(*s.t.axe, u"m_MaterialID") = 5;
            Inside(machine, *s.spec, u"m_30Melee").Get<uint8_t>(u"m_WpnCharacter") = 2;
            p.state.surfaces = &make(u"SHGame.SHSemanticMaterial2Manager"), in(*s.t.axe, u"m_Owner") = p.person, shakes = 0;
            return h;
        }
        void strikes(Hitter& h, bool level = false) // from the beginning
        {
            EndBlow(machine, *h.s.blow), count(*h.s.t.action, u"m_Status") = 2, real(*h.s.t.axe, u"m_Durability") = 90;
            BeginBlow(machine, h.p().state, *h.s.blow, h.s.t.action, *h.plays, 0.1f, 0.1f, nullptr), yes(*h.s.blow, u"m_TestLevel") = level;
        }
        auto aims(Hitter& h, ScriptObject& at_whom, ScriptObject* component = nullptr, float wear = 1)
        {
            const Members one = more(*h.s.blow, u"m_Targets");
            one.Get<ScriptObject*>(u"m_Actor") = &at_whom, one.Get<ScriptObject*>(u"m_Component") = component, one.Get<float>(u"m_WearOutCoef") = wear;
        }
        void goes_on(Hitter& h, float seconds = 0.8f) { GoOnWithBlow(machine, h.p().state, *h.s.blow, seconds, h.left); }
        auto flags(Hitter& h, int32_t i = 0) { return at(*h.s.blow, u"m_Targets", i).Get<int32_t>(u"m_Flags"); }
        // Something that can be hurt: 10 around, 40 up and down
        auto vase(Person& p, const Vector& where) -> ScriptObject& { return thing(p, u"SHGame.Vase", where, 10, 40); }
        auto body_of(ScriptObject& o) -> ScriptObject* { return in(o, u"CollisionComponent"); }

        // The ground hangs over, at x = 200 it is 60 high, or it rises to there: two triangles, seen from both sides. What it is drawn with is given back.
        auto wall(Person& p, bool rises = false) -> ScriptObject&
        {
            ScriptObject &ground = thing(p, u"Engine.Terrain", { 0, 0, 0 }, 1, 1), &plate = make(u"Engine.StaticMeshComponent"), &shape_of = make(u"Engine.Object"), &paint = make(u"Engine.MaterialInstanceConstant");
            yes(*body_of(ground), u"BlockNonZeroExtent") = yes(*body_of(ground), u"BlockZeroExtent") = false;
            MeshShape& facts = p.state.meshes[&shape_of];
            facts.can_be_drawn = true;
            facts.bounds = { { { 160, 0, 0 }, { 300, 200, 200 } }, 420 }, facts.points = { { 460, -200, -200 }, { 460, 200, -200 }, { 60, 200, 200 }, { 60, -200, 200 } };
            if (rises)
                facts.points = { { -140, -200, -200 }, { -140, 200, -200 }, { 260, 200, 200 }, { 260, -200, 200 } };
            facts.triangles = { { { 0, 1, 2 }, 0 }, { { 0, 2, 3 }, 0 }, { { 2, 1, 0 }, 0 }, { { 3, 2, 0 }, 0 } }, facts.nodes = { { { -140, -200, -200 }, { 460, 200, 200 }, true, 4, 0 } };
            in(plate, u"StaticMesh") = &shape_of, vector(plate, u"Scale3D") = { 1, 1, 1 }, real(plate, u"Scale") = real(plate, u"BoundsScale") = 1, put(plate, u"Materials", &paint), put(ground, u"Components", &plate);
            for (const char16_t* flag : { u"CollideActors", u"BlockActors", u"BlockZeroExtent", u"BlockNonZeroExtent" })
                yes(plate, flag) = true;
            AttachComponent(machine, p.state, plate, &ground, ActorToWorld(machine, ground));
            return paint;
        }

        void WayOfAWeapon()
        {
            Hitter h = hitter();
            Person& p = h.p();
            ScriptObject &model = *h.s.model, &blow = *h.s.blow;
            strikes(h);
            const auto pieces = [&]() -> std::vector<Stroke> { const auto* all = reinterpret_cast<const Stroke*>(list(blow, u"m_Segments").data); return { all, all + list(blow, u"m_Segments").count }; };
            goes_on(h, 0.01f); // 3 along x, in one step
            std::vector<Stroke> all = pieces();
            Expect(all.size() == 2 && all[0].part == 0 && all[1].part == 1 && all[0].extent == 3 && all[1].extent == 4 && Near(all[0].a, { 34, 2, 52 }, 0.03f) && Near(all[0].b, { 34, 20, 57 }, 0.03f) && Near(all[1].b, { 34, 0, 92 }, 0.03f) && Near(all[0].time, 0.01f),
                   "each part of a weapon goes a piece of its way");
            Expect(Near(real(model, u"m_CurrTime"), 0.11f) && Near(real(model, u"m_PrevTime"), 0.1f) && count(model, u"m_CurrSample") == 0 && Near(at(model, u"m_NData", 0).Get<Vector>(u"m_Pos"), { 34, 20, 57 }, 0.03f), "and is there then");
            const int32_t before = count(blow, u"m_DbgGenSegNum");
            real(*p.mesh, u"GlobalAnimRateScale") = 0.5f, real(*h.plays, u"Rate") = 2, Inside(machine, *in(model, u"m_AnimCacheRec"), u"m_AnimData").Get<float>(u"m_Rate") = 4;
            goes_on(h, 0.01f); // from 0.11 to 0.15: a way of 12, the first piece of it up to 0.1125
            all = pieces();
            bool even = !all.empty() && count(blow, u"m_DbgGenSegNum") == before + int32_t(all.size());
            float last = 34, time = 0;
            for (const Stroke& one : all)
                if (one.part == 0)
                    even &= one.a.x > last && one.a.x - last <= 7 && one.time > time, last = one.a.x, time = one.time;
            Expect(even && Near(last, 46, 0.03f) && Near(time, 0.04f) && Near(real(model, u"m_CurrTime"), 0.15f) && count(model, u"m_CurrSample") == 3, "as fast as the animation is played, from sample to sample");
            real(model, u"m_HitAccuracy") = 0.5f, goes_on(h, 0.00125f); // 1.5
            all = pieces();
            Expect(all.size() == 10 && all[4].part == 0 && Near(all[4].a.x - all[2].a.x, 0.375f, 0.01f) && Near(all[9].time, 0.005f), "in more steps if it has to be exact");
            real(model, u"m_HitAccuracy") = 100, goes_on(h, 1);
            Expect(Near(real(model, u"m_CurrTime"), 0.9f) && Near(pieces().back().a.x, 271, 0.05f), "up to the end of the blow");
            goes_on(h, 1);
            Expect(Near(real(model, u"m_CurrTime"), 0.9f) && Near(pieces().back().a.x, 271, 0.05f), "where it stays");

            // With a segment from the body to the weapon
            ResizeArray(ElementOf(machine, *p.mesh, u"SpaceBases"), list(*p.mesh, u"SpaceBases"), 2);
            for (int32_t i = 0; i < 2; i++)
                at(*p.mesh, u"SpaceBases", i).Get<Quaternion>(u"Rotation").w = 1, at(*p.mesh, u"SpaceBases", i).Get<float>(u"Scale") = 1;
            vector(*slot_of(*h.s.t.h.skin, u"Sockets"), u"RelativeScale") = { 1, 1, 1 };
            yes(model, u"m_AddSpecSeg") = true, named(model, u"m_SocketNameSpec") = name(u"RightHand"), strikes(h), goes_on(h, 0.03f);
            all = pieces();
            const Stroke& arm = all.back();
            Expect(arm.part == 2 && arm.extent == 2 && Near(arm.a, { 0, 0, 52 }, 0.03f) && std::abs(arm.b.x - arm.a.x) > 30, "the arm strikes too if it should");
            ScriptObject& motion = *in(model, u"m_AnimCacheRec");
            strikes(h), goes_on(h, 1), all = pieces();
            {
                const Members way = Inside(machine, motion, u"m_AnimData").InList(u"m_Parts", 0), last_one = way.InList(u"m_Samples", way.Get<ScriptArray>(u"m_Samples").count - 1);
                const Vector base = last_one.Get<Vector>(u"m_BasePos");
                Expect(all.back().part == 2 && base.x > 200 && Near(all.back().b, { base.x, base.y, base.z + 42.19f }, 0.01f), "up to the end of the blow, too");
            }
            named(model, u"m_SocketNameSpec") = name(u"Nowhere");
            Expect(fails([&] { goes_on(h, 0.001f); }, "does not have") && fails([&] { goes_on(h, 0.03f); }, "does not have"), "if there is such a point");
            yes(model, u"m_AddSpecSeg") = false;

            // How fast it is
            yaw(p) = 16384;
            Stroke one = all[0];
            one.time = 0.02f;
            Expect(Near(SpeedOfSwing(machine, model, one), { 0, 300, 0 }, 0.5f), "it is as fast as its middle");
            one.time = 5;
            Expect(Near(SpeedOfSwing(machine, model, one), { 0, 300, 0 }, 0.5f), "at the end as fast as before");
            one.time = -5;
            Expect(fails([&] { SpeedOfSwing(machine, model, one); }, "before its animation"), "but not before it");
            yaw(p) = 0, one.time = 0.02f;
            Inside(machine, *in(model, u"m_WpnCacheRec"), u"m_DmgModel").InList(u"m_Segments", 0).Get<int32_t>(u"m_NodeA") = 3;
            Expect(fails([&] { SpeedOfSwing(machine, model, one); }, "its animation does not have"), "and only for what the animation knows");
            Inside(machine, *in(model, u"m_WpnCacheRec"), u"m_DmgModel").InList(u"m_Segments", 0).Get<int32_t>(u"m_NodeA") = 1;
            const Members moment = Inside(machine, motion, u"m_AnimData").InList(u"m_Parts", 0).InList(u"m_Samples", 1);
            strikes(h), moment.Get<ScriptArray>(u"m_Pos").count = 1;
            Expect(fails([&] { goes_on(h, 0.03f); }, "all points"), "each point of the weapon has to be known");
            moment.Get<ScriptArray>(u"m_Pos").count = 3, in(model, u"m_WpnCacheRec") = nullptr;
            Expect(fails([&] { goes_on(h, 0.03f); }, "needs"), "and its form");
        }

        void HitsPeople()
        {
            Hitter h = hitter();
            Person& p = h.p();
            ScriptObject &blow = *h.s.blow, &action = *h.s.t.action, &axe = *h.s.t.axe;
            ScriptObject& victim = thing(p, u"SHGame.SHPawn", { 150, 0, 62 }, 10, 40);
            ScriptObject& shell = *(in(victim, u"Mesh") = body_of(victim));
            yes(victim, u"CanBeInjured") = true, count(victim, u"Health") = 100;
            ScriptObject &mind = make(u"SHGame.SHAIController"), &brain = make(u"OurGameAI.Brain"), &services = make(u"OurGameAI.AIServiceLayerSimple"), &input = make(u"SHGameAI.SHAIServiceInput");
            in(victim, u"Controller") = &mind, in(mind, u"Pawn") = &victim, in(mind, u"m_BrainWrapper") = &brain, in(brain, u"m_Services") = &services;
            InsertInArray(ElementOf(machine, services, u"m_ServiceNameBackup"), list(services, u"m_ServiceNameBackup"), 0, 1), put(services, u"m_ServiceBackup", &input);
            const auto news = [&] { return list(input, u"m_OtherRequests").count; };
            const auto last = [&] { return harm_in(input, news() - 1); };
            const auto did = [&]() -> ScriptArray& { return list(*p.person, u"m_NewActions"); };
            const auto anew = [&](float wear = 1) { ResizeArray(ElementOf(machine, *p.person, u"m_NewActions"), did(), 0), strikes(h), aims(h, victim, nullptr, wear); };

            real(action, u"m_PowerAttackCharge") = 0.5f, anew(), goes_on(h);
            const Vector where = last().Get<Vector>(u"m_Location");
            Expect(news() == 1 && flags(h) == 2 && last().Get<int32_t>(u"m_Damage") == 28 && last().Get<int32_t>(u"m_Reaction") == 7 && last().Get<ScriptObject*>(u"m_Instigator") == p.person && last().Get<ScriptObject*>(u"m_DamageType") == kind(u"SHGame.SHDamageType") &&
                       last().Get<uint8_t>(u"m_AttackType") == 3 && last().Get<uint8_t>(u"m_WpnCharacter") == 2 && last().Get<uint8_t>(u"m_WpnMaterial") == 5 && last().Get<float>(u"m_PowerAttackCharge") == 0.5f && !last().Get<bool>(u"m_Blocked"),
                   "a blow hurts somebody once");
            Expect(where.x > 120 && where.x < 150 && last().Get<ScriptObject*>(u"m_Component") == &shell && Near(last().Get<Vector>(u"m_Velocity"), { 300, 0, 0 }, 0.5f) && last().Get<Vector>(u"m_Normal").x < 0 && last().Get<Vector>(u"m_Normal") == vector(blow, u"m_HitNormalsAccum") == false,
                   "where it meets them");
            Expect(did().count == 1 && reinterpret_cast<ScriptObject**>(did().data)[0]->type->id == program.Find(u"SHGame.PawnActionHit") && in(*reinterpret_cast<ScriptObject**>(did().data)[0], u"m_Actor") == &victim && shakes == 1 && !yes(blow, u"m_FirstHit"), "whoever strikes feels it");
            const Vector* const notes = places(blow, u"m_DbgHits");
            Expect(list(blow, u"m_DbgHits").count == 6 && notes[0] == where && notes[4] == where && notes[1] == last().Get<Vector>(u"m_Normal") && Near(notes[5], { 300, 0, 0 }, 0.5f) && Near(vector(blow, u"m_VisCheckOrigin"), { 0, 0, 72.19f }), "it is written down");
            Expect(real(axe, u"m_Durability") == 83 && !yes(blow, u"m_ApplyWearOut"), "and the axe wears off once");

            // More or less of it
            real(action, u"m_PowerAttackCharge") = 0.6f, anew(0.5f), goes_on(h);
            Expect(last().Get<int32_t>(u"m_Damage") == 50 && last().Get<int32_t>(u"m_Reaction") == 8 && real(axe, u"m_Durability") == 86, "a strong blow is worse");
            in(action, u"m_Target") = &victim, anew(), in(action, u"m_Target") = &victim, goes_on(h);
            const bool usual = last().Get<int32_t>(u"m_Damage") == 50;
            yes(action, u"m_Finishing") = true, anew(), goes_on(h);
            const bool another = last().Get<int32_t>(u"m_Damage") == 50;
            anew(), in(action, u"m_Target") = &victim, goes_on(h);
            Expect(usual && another && last().Get<int32_t>(u"m_Damage") == 123456, "the last one ends whom it is for");
            yes(action, u"m_Finishing") = false;

            // Who wards it off
            SetPawnState(machine, victim, 2, true, nullptr);
            const auto turned = [&](int32_t to) { Field<Rotator>(machine, victim, u"Rotation").yaw = to, anew(), goes_on(h); return did().count == 2; };
            const bool away = !turned(0) && !turned(16000), towards = turned(32768) && reinterpret_cast<ScriptObject**>(did().data)[1]->type->id == program.Find(u"SHGame.PawnActionBlocked"), aside = turned(16800) && turned(-16800) && !turned(-16000);
            Expect(away && towards && aside, "somebody wards off what is before them");
            SetPawnState(machine, victim, 2, false, nullptr);

            // Who is not hit
            const int32_t so_far = news();
            anew(), yes(victim, u"bDeleteMe") = true, goes_on(h);
            const bool gone = list(blow, u"m_Targets").count == 0;
            yes(victim, u"bDeleteMe") = false, anew(), at(blow, u"m_Targets", 0).Get<ScriptObject*>(u"m_Actor") = nullptr, goes_on(h);
            const bool nobody = list(blow, u"m_Targets").count == 0;
            anew(), at(blow, u"m_Targets", 0).Get<int32_t>(u"m_Flags") = 2, goes_on(h);
            Expect(gone && nobody && news() == so_far && flags(h) == 2, "nobody is hit twice, or after they are gone");
            yes(victim, u"CanBeInjured") = false, anew(), goes_on(h);
            Expect(flags(h) == 2 && news() == so_far, "somebody who cannot be hurt is not");
            yes(victim, u"CanBeInjured") = true;
            ScriptObject& between = thing(p, u"Engine.Actor", { 60, 0, 72 }, 10, 40);
            yes(between, u"bWorldGeometry") = true, anew(), goes_on(h);
            const bool hidden = flags(h) == 0;
            yes(between, u"bBlockActors") = false, anew(), goes_on(h);
            Expect(hidden && flags(h) == 2, "nor is somebody behind a wall");
            yes(*body_of(between), u"BlockZeroExtent") = yes(*body_of(between), u"BlockNonZeroExtent") = false;

            // It stops
            anew(), yes(blow, u"m_StopOnHit") = true, goes_on(h);
            const float stopped = real(*p.mesh, u"ForcedDeltaTime");
            Expect(!in(blow, u"m_AttackAction") && yes(action, u"m_StoppedDueToCollision") && stopped > 0.3f && stopped < 0.4f, "it may stop there");

            // Whoever has no player asks first whom they may hit
            ScriptObject* const own = in(*p.person, u"Controller");
            in(*p.person, u"Controller") = &make(u"SHGame.SHAIController"), anew();
            Expect(fails([&] { goes_on(h); }, "something that thinking needs"), "whoever has no player needs somebody who thinks");
            in(*p.person, u"Controller") = nullptr, shakes = 0, anew(), goes_on(h);
            Expect(flags(h) == 2 && shakes == 0, "nobody's controller shakes");
            in(*p.person, u"Controller") = own;

            // The bodies that stand for a person
            ScriptObject &parts = *(in(victim, u"m_DmgModel") = &make(u"SHGame.SHPawnDamageModel")), &matter = make(u"Engine.PhysicalMaterial");
            in(parts, u"m_SkelMesh") = &shell, vector(parts, u"m_Scale") = { 1, 1, 1 };
            const auto ball = [&](float z, float radius, const char16_t* bone, int32_t number, bool valid) {
                ScriptObject& setup = make(u"Engine.RB_BodySetup");
                named(setup, u"BoneName") = name(bone);
                const Members geometry = Inside(machine, setup, u"AggGeom");
                InsertInArray(geometry.ElementOf(u"SphereElems"), geometry.Get<ScriptArray>(u"SphereElems"), 0, 1);
                geometry.InList(u"SphereElems", 0).Get<Matrix>(u"TM") = Matrix::FromRotationAndOrigin({}, {}), geometry.InList(u"SphereElems", 0).Get<float>(u"Radius") = radius;
                const Members one = more(parts, u"m_Data");
                one.Get<ScriptObject*>(u"m_RBodyDef") = &setup, one.Get<ScriptObject*>(u"m_PhysMaterial") = &matter, one.Get<int32_t>(u"m_RBodyIndex") = number, one.Get<bool>(u"m_Valid") = valid, one.Get<Matrix>(u"m_BoneMatrix") = Matrix::FromRotationAndOrigin({}, { 200, 0, z });
            };
            const int32_t before = news();
            ball(60, 40, u"Lost", 3, false), ball(80, 7, u"Head", 4, true), ball(62, 7, u"Hips", 6, true), ball(78, 7, u"Neck", 7, true);
            const Members around = Inside(machine, parts, u"m_BBox");
            around.Get<Vector>(u"Min") = { 80, -20, 40 }, around.Get<Vector>(u"Max") = { 212, 20, 80 }, anew(), goes_on(h);
            Expect(news() == before && flags(h) == 0, "without a box around them they are not there");
            around.Get<uint8_t>(u"IsValid") = 1;
            anew(), goes_on(h);
            Expect(news() == before + 1 && flags(h) == 2 && last().Get<ScriptName>(u"m_BoneName") == name(u"Hips") && last().Get<ScriptObject*>(u"m_PhyMaterial") == &matter && last().Get<Vector>(u"m_Location").x > 180 && last().Get<Vector>(u"m_Location").x < 200, "the first body on the way is hit");
            around.Get<Vector>(u"Max").y = 1, around.Get<Vector>(u"Min").y = -1, around.Get<Vector>(u"Min").z = 93, around.Get<Vector>(u"Max").z = 95, anew(), goes_on(h);
            const bool over = flags(h) == 1;
            around.Get<Vector>(u"Min").z = 40, around.Get<Vector>(u"Min").x = 300, around.Get<Vector>(u"Max").x = 310, anew(), goes_on(h);
            const bool behind = flags(h) == 1;
            around.Get<Vector>(u"Min").x = 80, around.Get<Vector>(u"Min").y = 21, around.Get<Vector>(u"Max").y = 30, anew(), goes_on(h);
            Expect(over && behind && flags(h) == 1 && news() == before + 1, "who is far from the way is left out");
            around.Get<Vector>(u"Min") = { 80, -20, 40 }, SetPawnState(machine, victim, 11, true, nullptr), anew(), goes_on(h);
            Expect(news() == before + 2 && last().Get<Vector>(u"m_Location").x < 150, "somebody may be without them for a while");
            SetPawnState(machine, victim, 11, false, nullptr);

            // A thick weapon meets what is before its middle
            const Members form = Inside(machine, *in(*h.s.model, u"m_WpnCacheRec"), u"m_DmgModel");
            for (int32_t i = 0; i < 2; i++)
                form.InList(u"m_Segments", i).Get<float>(u"m_Extent") = 8;
            anew(), goes_on(h);
            const Vector thin = last().Get<Vector>(u"m_Location");
            for (int32_t i = 0; i < 2; i++)
                form.InList(u"m_Segments", i).Get<float>(u"m_Extent") = 8.01f;
            anew(), goes_on(h);
            const Vector* const thick = places(blow, u"m_DbgHits");
            Expect(Near(thick[0], thin, 0.1f) && !Near(thick[4], thick[0], 1) && news() == before + 4 && last().Get<Vector>(u"m_Location") == thick[4], "a thick weapon meets them with its side");
        }

        // Things, and the building
        void HitsThings()
        {
            Hitter h = hitter();
            Person& p = h.p();
            ScriptObject &blow = *h.s.blow, &action = *h.s.t.action, &axe = *h.s.t.axe;
            real(action, u"m_PowerAttackCharge") = 0;
            ScriptObject& pot = vase(p, { 150, 0, 62 });
            strikes(h), aims(h, pot, body_of(pot), 0.25f), goes_on(h);
            const Members info = Inside(machine, pot, u"Where");
            Expect(flags(h) == 2 && count(pot, u"Damage") == 28 && in(pot, u"By") == p.mind && in(pot, u"Causer") == p.person && in(pot, u"Kind") == kind(u"SHGame.SHDamageType") && Near(vector(pot, u"Speed"), { 300, 0, 0 }, 0.5f) && vector(pot, u"Place").x > 120 && vector(pot, u"Place").x < 150 &&
                       info.Get<ScriptObject*>(u"HitComponent") == body_of(pot) && list(*p.person, u"m_NewActions").count == 0,
                   "a thing is told how it was hurt");
            Expect(real(axe, u"m_Durability") == 89 && list(blow, u"m_Hits").count == 1, "the axe wears off less");
            ScriptObject& far_one = vase(p, { 500, 0, 62 });
            strikes(h), aims(h, far_one, body_of(far_one)), goes_on(h);
            const bool left_out = flags(h) == 1 && count(blow, u"m_DbgActorChecksNum") == 0;
            ScriptObject& beside = thing(p, u"SHGame.Vase", { 150, 12, 105 }, 3, 40); // near the way
            strikes(h), aims(h, beside, body_of(beside)), goes_on(h);
            Expect(left_out && flags(h) == 0 && count(blow, u"m_DbgActorChecksNum") > 0, "it has to meet it");
            ScriptObject& here = vase(p, { 34, 10, 62 });
            strikes(h), aims(h, here, body_of(here)), goes_on(h, 0.01f);
            Expect(flags(h) == 2 && count(blow, u"m_DbgActorChecksNum") == 2, "one that it begins in is looked at from the other end too");
            yes(here, u"bBlockActors") = yes(beside, u"bBlockActors") = false;
            yes(pot, u"bBlockActors") = false;
            ScriptObject& mute = thing(p, u"Engine.Actor", { 150, 0, 62 }, 10, 40);
            strikes(h), aims(h, mute, body_of(mute));
            Expect(fails([&] { goes_on(h); }, "cannot be hurt"), "something that hears nothing cannot be hurt");
            yes(*body_of(mute), u"BlockZeroExtent") = yes(*body_of(mute), u"BlockNonZeroExtent") = false, yes(pot, u"bBlockActors") = true;

            // Thick ones
            const Members form = Inside(machine, *in(*h.s.model, u"m_WpnCacheRec"), u"m_DmgModel");
            for (int32_t i = 0; i < 2; i++)
                form.InList(u"m_Segments", i).Get<float>(u"m_Extent") = 9;
            strikes(h), aims(h, pot, body_of(pot)), goes_on(h);
            const Vector* notes = places(blow, u"m_DbgHits");
            Expect(flags(h) == 2 && vector(pot, u"Place") == notes[4] && std::abs(notes[4].x - 140) < 1.5f && notes[0].x < 134, "a thick weapon meets the side of a thing");
            for (int32_t i = 0; i < 2; i++)
                form.InList(u"m_Segments", i).Get<float>(u"m_Extent") = 3;

            // The building
            wall(p);
            strikes(h, true), goes_on(h);
            Expect(!yes(blow, u"m_TestLevel") && list(blow, u"m_DbgHits").count == 6 && std::abs(places(blow, u"m_DbgHits")[0].x - 166) < 5 && count(blow, u"m_DbgLevelChecksNum") > 0 && real(axe, u"m_Durability") == 90, "the building is hit once, which does not wear off an axe");
            strikes(h, true), yes(blow, u"m_StopOnHit") = true, goes_on(h);
            Expect(!in(blow, u"m_AttackAction"), "it stops a blow too");
            strikes(h, false), yes(blow, u"m_StopOnHit") = true, goes_on(h);
            Expect(list(blow, u"m_DbgHits").count == 0 && in(blow, u"m_AttackAction") == &action, "if it is asked for");
            for (int32_t i = 0; i < 2; i++)
                form.InList(u"m_Segments", i).Get<float>(u"m_Extent") = 9;
            strikes(h, true), goes_on(h);
            notes = places(blow, u"m_DbgHits");
            Expect(Near(notes[4], { notes[0].x - notes[1].x * 9, notes[0].y - notes[1].y * 9, notes[0].z - notes[1].z * 9 }, 0.01f) && notes[1].x < -0.5f, "a thick weapon meets the building with its side");
            p.state.surfaces = nullptr, strikes(h, true);
            Expect(fails([&] { goes_on(h); }, "no surfaces"), "the title knows surfaces");
        }

        // What is heard where it hits
        void Surfaces()
        {
            Hitter h = hitter();
            Person& p = h.p();
            EngineState& state = p.state;
            ScriptObject &paint = wall(p), &base = make(u"Engine.MaterialInterface"), &plaster = make(u"Engine.PhysicalMaterial"), &loud = make(u"Engine.SoundCue"), &engine = make(u"Engine.GameEngine"), &player = make(u"Engine.LocalPlayer");
            in(paint, u"PhysMaterial") = &plaster, real(loud, u"MaxAudibleDistance") = 5000;
            state.engine = &engine, in(player, u"Actor") = p.mind, put(engine, u"GamePlayers", &player);
            const auto surface = [&]() -> ScriptObject& { return make(u"SHGame.SHSemanticMaterial2_Standard"); };
            const auto means = [&](ScriptObject& matter, ScriptObject& what) { in(*(in(matter, u"PhysicalMaterialProperty") = &make(u"SHGame.SHPhysicalMaterialProperty")), u"m_SemanticMaterial") = &what; };
            const auto sounds = [&](ScriptObject& of, uint8_t world, ScriptObject* sound) -> ScriptObject& {
                ScriptObject& one = make(u"SHGame.SHSemanticMaterial2Def_Standard");
                byte(one, u"m_WorldType") = world, Inside(machine, one, u"m_Melee").Get<ScriptObject*>(u"m_Sound") = sound, Inside(machine, one, u"m_Melee").Get<int32_t>(u"m_Decal") = -1, put(of, u"m_Definitions", &one);
                return one;
            };
            const auto heard = [&] { strikes(h, true); return fails([&] { goes_on(h); }, "ClientHearSound"); };
            const auto silent = [&] { strikes(h, true), goes_on(h); return list(*h.s.blow, u"m_DbgHits").count == 6; };
            ScriptObject &usual = surface(), &own = surface();
            Expect(silent(), "where nothing is known nothing is heard");
            in(*state.surfaces, u"m_DefMaterialStandard") = &usual;
            const bool nothing = silent();
            ScriptObject &first = sounds(usual, 0, &loud);
            sounds(usual, 1, nullptr);
            Expect(nothing && heard(), "something usual is heard");
            ScriptObject &game = make(u"SHGame.SHGameInfo"), &world = *(in(game, u"WorldState") = &make(u"SHGame.WorldState"));
            float* const lasts = &real(game, u"m_WeaponDurabilityMultiplier");
            lasts[0] = 1, lasts[1] = 2, lasts[2] = 4;
            in(*p.info, u"Game") = &game, Inside(machine, world, u"WorldType").Get<uint8_t>(u"Current") = 1;
            const bool another = silent();
            Inside(machine, world, u"WorldType").Get<uint8_t>(u"Current") = 2;
            Expect(another && silent(), "in another world something else");
            Inside(machine, world, u"WorldType").Get<uint8_t>(u"Current") = 0;

            // What it is made of, or what that is a kind of
            means(plaster, own), Inside(machine, first, u"m_Melee").Get<ScriptObject*>(u"m_Sound") = nullptr;
            const bool still_usual = silent();
            ScriptObject& rough = sounds(own, 0, &loud);
            Expect(still_usual && heard(), "what a wall is made of has a sound of its own");
            ScriptObject& stone = make(u"Engine.PhysicalMaterial");
            in(stone, u"Parent") = &plaster, in(paint, u"PhysMaterial") = &stone;
            const bool of_parent = heard();
            in(stone, u"PhysicalMaterialProperty") = &make(u"SHGame.SHPhysicalMaterialProperty");
            Expect(of_parent && heard(), "or that of which it is a kind");
            const Members special = more(rough, u"m_MeleeSpec");
            special.Get<uint8_t>(u"m_ID") = 5, special.Get<int32_t>(u"m_Decal") = -1;
            const bool of_axe = silent();
            special.Get<uint8_t>(u"m_ID") = 4;
            Expect(of_axe && heard(), "a kind of weapon may sound in its own way");

            // What a wall is drawn with, or what that is a kind of
            in(paint, u"PhysMaterial") = nullptr;
            const bool bare = silent();
            in(paint, u"Parent") = &base;
            const bool plain = silent();
            in(base, u"PhysMaterial") = &plaster;
            const bool from_below = heard();
            in(base, u"PhysMaterial") = nullptr, in(paint, u"PhysMaterial") = &plaster;
            Expect(bare && plain && from_below && heard(), "what a wall is drawn with says what it is made of");
            Inside(machine, rough, u"m_Melee").Get<ScriptObject*>(u"m_Sound") = nullptr;

            // What flies off, and marks
            ScriptObject& dust = make(u"Engine.ParticleSystem");
            Inside(machine, rough, u"m_Melee").Get<ScriptObject*>(u"m_Particle") = &dust;
            const bool nowhere = silent();
            in(*p.info, u"MyEmitterPool") = &loud;
            const bool no_pool = silent();
            makes_effects(p);
            const bool flies = silent();
            const auto dusty = effects(p);
            const Vector* const notes = places(*h.s.blow, u"m_DbgHits"); // the normal is -0.7071, 0, -0.7071, the place is the fifth
            const Rotator turned = dusty.empty() ? Rotator{} : Field<Rotator>(machine, *dusty[0], u"Rotation");
            Expect(nowhere && no_pool && flies && dusty.size() == 1 && in(*dusty[0], u"Template") == &dust && yes(*dusty[0], u"bIsActive") && Near(vector(*dusty[0], u"Translation"), notes[4], 0.01f) && std::abs(turned.pitch + 8192) < 3 && std::abs(std::abs(turned.yaw) - 32768) < 3,
                "something flies off");
            Inside(machine, rough, u"m_Melee").Get<ScriptObject*>(u"m_Particle") = nullptr;
            int32_t& mark = Inside(machine, rough, u"m_Melee").Get<int32_t>(u"m_Decal");
            ScriptObject& marks_of = *(in(*p.info, u"MyDecalManager") = &make(u"SHGame.SHDecalManager"));
            mark = 0;
            const bool no_mark = silent();
            put(marks_of, u"m_DecalMaterialsMelee", nullptr), strikes(h, true);
            const bool marked = fails([&] { goes_on(h); }, "without a pattern");
            mark = 1;
            const bool unknown = silent();
            Expect(no_mark && marked && unknown, "nor are marks");
            {
                Hitter other = hitter(); // the weapon gets into this wall with its handle, from below: there is nothing to see
                Person& they = other.p();
                in(wall(they, true), u"PhysMaterial") = &plaster, in(*they.info, u"MyDecalManager") = &marks_of, they.state.engine = &engine, mark = 0;
                strikes(other, true), goes_on(other);
                Expect(list(*other.s.blow, u"m_DbgHits").count == 6, "nothing is marked where a weapon is inside already");
            }

            // The weapon itself
            mark = -1;
            const Members effects = Inside(machine, *h.s.spec, u"m_30Melee").Inside(u"m_XEffects");
            effects.Get<ScriptObject*>(u"m_Sound") = &loud;
            const bool at_first = heard();
            strikes(h, true), yes(*h.s.blow, u"m_FirstHit") = false, goes_on(h);
            effects.Get<ScriptObject*>(u"m_Sound") = nullptr;
            Expect(at_first, "a weapon is heard when it hits first");

            // How it wears off
            ScriptObject &axe = *h.s.t.axe, &pot = vase(p, { 150, 0, 62 });
            float& left = real(axe, u"m_Durability");
            real(*h.s.t.action, u"m_PowerAttackCharge") = 0.5f; // 7
            const auto wears = [&](float from, float by = 1) { strikes(h), left = from, aims(h, pot, body_of(pot), by), goes_on(h); return left; };
            const bool easy = wears(50) == 43;
            byte(game, u"SHGameDifficulty") = 1;
            const bool medium = wears(50) == 46; // 3.5 and a half
            byte(game, u"SHGameDifficulty") = 2;
            const bool hard = wears(50) == 48;
            byte(game, u"SHGameDifficulty") = 4;
            const bool odd = fails([&] { wears(50); }, "a difficulty without");
            byte(game, u"SHGameDifficulty") = 0;
            Expect(easy && medium && hard && odd && wears(50, 0) == 50, "how fast it wears off depends on how hard the game is");
            count(*h.power, u"m_Durability") = 0;
            const bool for_ever = wears(50) == 50;
            count(*h.power, u"m_Durability") = 1;
            Expect(for_ever && wears(50) == 43, "some last for ever");
            const Members worn = Inside(machine, *h.s.spec, u"m_40Destruction").Inside(u"m_XEffects");
            worn.Get<ScriptObject*>(u"m_WearOutSound") = &loud;
            const bool not_yet = wears(14.5f) == 7.5f, soon = fails([&] { wears(14); }, "ClientHearSound");
            in(axe, u"m_Owner") = nullptr;
            Expect(not_yet && soon && wears(10) == 3, "it is heard when it nearly breaks");
            in(axe, u"m_Owner") = p.person, worn.Get<ScriptObject*>(u"m_WearOutParticle") = &loud, worn.Get<ScriptObject*>(u"m_WearOutSound") = nullptr;
            Expect(wears(10) == 3, "what flies off then needs a joint");
            worn.Get<ScriptObject*>(u"m_WearOutParticle") = worn.Get<ScriptObject*>(u"m_WearOutSound") = nullptr;
            ScriptObject* const form_of = in(*h.s.model, u"m_WpnCacheRec");
            wears(7);
            Expect(!in(*h.s.blow, u"m_Weapon") && !in(*h.s.blow, u"m_AttackAction") && list(*h.s.blow, u"m_Targets").count == 0 && form_of && !in(*h.s.model, u"m_WpnCacheRec") && !h.left.weapon, "a blow ends when its weapon breaks");
            in(*h.s.blow, u"m_Weapon") = &axe, in(*h.s.model, u"m_WpnCacheRec") = form_of;
            {
                // What flies off goes away from all that the blow met, and from where the weapon goes, a fifth as fast.
                Vector flies;
                machine.Register(u"SHGame.SHSimplePhysObject.Setup", [&](NativeCall& call) { std::memcpy(&flies, call.Place(0) + 28, sizeof(flies)); });
                byte(*machine.DefaultObject(kind(u"SHGame.SHSimplePhysObject")), u"Role") = byte(*machine.DefaultObject(kind(u"Engine.Actor")), u"Role") = 3;
                state.levels[0].object = state.current = &make(u"Engine.Object");
                const Members end = Inside(machine, *h.s.spec, u"m_40Destruction");
                ResizeArray(end.ElementOf(u"m_Parts"), end.Get<ScriptArray>(u"m_Parts"), 1);
                ScriptObject &piece = *(end.InList(u"m_Parts", 0).Get<ScriptObject*>(u"m_Mesh") = &make(u"Engine.SkeletalMesh")), &shape_of = *in(*in(axe, u"m_Mesh"), u"SkeletalMesh"), &moves = make(u"SHGame.SHSocketRTimeData");
                end.InList(u"m_Parts", 0).Get<ScriptObject*>(u"m_PhyAsset") = &make(u"Engine.PhysicsAsset");
                yes(socket(piece, u"joint", u"root", u"SHGame.SHSkeletalMeshSocket_WeaponBreakup"), u"m_Valid") = true, socket(shape_of, u"joint", u"root");
                state.skeletons[&piece].bones = { name(u"root") }, state.skeletons[&piece].parents = { 0 }, state.skeletons[&piece].rest = { {} }, state.skeletons[&piece].details = { { { 0 }, {}, false } };
                ScriptArray& known = list(*in(axe, u"m_Mesh"), u"SocketsData");
                ResizeArray(ElementOf(machine, *in(axe, u"m_Mesh"), u"SocketsData"), known, list(shape_of, u"Sockets").count);
                reinterpret_cast<ScriptObject**>(known.data)[known.count - 1] = &moves, vector(moves, u"CurrLinVel") = { 100, 0, 0 };
                ScriptObject& twin = vase(p, vector(pot, u"Location"));
                const auto breaks = [&](bool both) {
                    in(*h.s.blow, u"m_Weapon") = &axe, in(*h.s.model, u"m_WpnCacheRec") = form_of, flies = {};
                    strikes(h), left = 7, aims(h, pot, body_of(pot));
                    if (both)
                        aims(h, twin, body_of(twin));
                    goes_on(h);
                    return vector(*h.s.blow, u"m_HitNormalsAccum");
                };
                const auto as = [&](Vector way) { // the way is made one long
                    const float all = std::sqrt(way.x * way.x + way.y * way.y + way.z * way.z);
                    way = { way.x * 2 / all + 1, way.y * 2 / all, way.z * 2 / all };
                    const float now = std::sqrt(way.x * way.x + way.y * way.y + way.z * way.z);
                    return Near(flies, { way.x / now * 20, way.y / now * 20, way.z / now * 20 }, 0.01f);
                };
                const Vector met = breaks(false);
                const bool from_it = met.x < -0.5f && as(met);
                const Vector two = breaks(true);
                Expect(from_it && Near(two, { met.x * 2, met.y * 2, met.z * 2 }, 0.01f) && as(met), "its parts fly away from what it met");
                in(*h.s.blow, u"m_Weapon") = &axe, in(*h.s.model, u"m_WpnCacheRec") = form_of, ResizeArray(end.ElementOf(u"m_Parts"), end.Get<ScriptArray>(u"m_Parts"), 0);
            }
            Inside(machine, *h.s.spec, u"m_30Melee").Get<bool>(u"m_Stuck") = true;
            Expect(wears(7) == 0, "one that gets stuck does not break by a blow");
        }

        // As the hands say
        void HandsStrike()
        {
            Hitter h = hitter();
            Person& p = h.p();
            ScriptObject &hands = *h.s.t.h.hands, &pot = vase(p, { 150, 0, 62 });
            for (int32_t i = 0; i < 2; i++)
                for (const char16_t* time : { u"m_LightTime", u"m_Time2Shooting" })
                    real(*hand(h.s.t.h, i).Get<ScriptObject*>(u"m_AttackF"), time) = -1;
            strikes(h), aims(h, pot, body_of(pot)), TickHands(machine, p.state, hands, 0.2f);
            const bool early = flags(h) == 1;
            TickHands(machine, p.state, hands, 0.3f);
            Expect(early && flags(h) == 2 && count(pot, u"Damage") == 28, "whoever strikes goes on with it from time to time");
        }

        void Run()
        {
            machine.Register(u"Engine.PlayerController.ClientPlayForceFeedbackWaveform", [this](NativeCall&) { shakes++; });
            Throwing(), Notes(), Following(), FormsOfWeapons(), Blows(), Fists(), Targets(), NotesOfBlows(), WayOfAWeapon(), HitsPeople(), HitsThings(), Surfaces(), HandsStrike();
        }
    };
}

int main() { return RunTest<Attacks>(); }
