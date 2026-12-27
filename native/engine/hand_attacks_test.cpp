// What hands attack with, with people and things made here (no game data): a weapon that is thrown at somebody, and blows. The comparison with the original
// is native/parity/script_test.cpp.

#include "hands_people.h"

#include "animation_notes.h"
#include "hand_attacks.h"
#include "blows.h"
#include "bone_meshes.h"
#include "scalar_math.h"

namespace
{
    struct Attacks : Holders
    {
        using Holders::Holders;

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

        void Run() { Throwing(), Notes(), Following(), FormsOfWeapons(), Blows(), Fists(), Targets(), NotesOfBlows(); }
    };
}

int main() { return RunTest<Attacks>(); }
