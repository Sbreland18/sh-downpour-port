// What an animation moves of its person, with people made here (no game data).

#include "character_states_people.h"

#include "curves.h"
#include "root_motion.h"

namespace
{
    struct RootMotionTests : People
    {
        using People::People;

        static constexpr float kPart = 0.70710678f;
        const Quaternion quarter{ 0, 0, kPart, kPart }; // to the right

        struct Moving
        {
            std::unique_ptr<Person> of;
            BoneAtom root;
            bool moves = true;
        };
        auto matrix(ScriptObject& o, const char16_t* n) -> Matrix& { return Field<Matrix>(machine, o, n); }
        auto delta(Person& p) -> BoneAtom& { return Field<BoneAtom>(machine, *p.mesh, u"RootMotionDelta"); }
        auto modes(Person& p, int now, int before, int turning)
        {
            for (const char16_t* n : { u"RootMotionMode", u"PendingRMM", u"OldPendingRMM" })
                byte(*p.mesh, n) = uint8_t(now);
            byte(*p.mesh, u"PreviousRMM") = uint8_t(before), byte(*p.mesh, u"RootMotionRotationMode") = uint8_t(turning), count(*p.mesh, u"bRMMOneFrameDelay") = 0;
        }
        auto somebody(int now, int before, int turning, const BoneAtom& root)
        {
            Moving r{ born(), root };
            Person& p = *r.of;
            p.state.search = 1, vector(*p.mesh, u"RootMotionAccelScale") = { 1, 1, 1 }, delta(p) = { {}, { 100, 200, 300 }, 1 }, vector(*p.mesh, u"RootMotionVelocity") = { 9, 9, 9 };
            matrix(*p.mesh, u"LocalToWorld") = Matrix::FromRotationAndOrigin({ 0, 16384, 0 }, { 7, 8, 9 }); // the mesh looks to y
            modes(p, now, before, turning);
            return r;
        }
        auto goes(Moving& s, float seconds = 0.5f) { MoveByRoot(machine, s.of->state, *s.of->mesh, s.root, s.moves, seconds); }
        auto same(const Quaternion& a, const Quaternion& b) { return std::abs(a.x - b.x) + std::abs(a.y - b.y) + std::abs(a.z - b.z) + std::abs(a.w - b.w) < 1e-5f; }

        void Run()
        {
            const BoneAtom step{ { 0, 0, 0, 1 }, { 3, 4, 5 }, 1 };
            {
                Moving s = somebody(1, 1, 0, step);
                Person& p = *s.of;
                const Vector before = vector(*p.person, u"Location");
                goes(s, 0);
                Expect(delta(p).place == Vector{ 100, 200, 300 } && vector(*p.mesh, u"RootMotionVelocity") == Vector{ 9, 9, 9 }, "nobody moves as long as no time passes");
                goes(s);
                Expect(Near(delta(p).place, { 96, 203, 305 }) && Near(vector(*p.mesh, u"RootMotionVelocity"), { -8, 6, 10 }) && same(delta(p).turn, { 0, 0, 0, 1 }) && vector(*p.person, u"Location") == before, "the way is kept for the next step");
                s.root = step, vector(*p.mesh, u"RootMotionAccelScale") = { 2, 1, 3 }, delta(p).place = {}, goes(s);
                Expect(Near(delta(p).place, { -8, 3, 15 }), "a longer one, if somebody says so");
                s.root = step, vector(*p.mesh, u"RootMotionAccelScale") = { 1, 1, 0 }, delta(p).place = {}, goes(s);
                Expect(Near(delta(p).place, { -4, 3, 0 }), "or a shorter one"), vector(*p.mesh, u"RootMotionAccelScale") = { 1, 1, 1 };

                yes(*p.mesh, u"bRootMotionExtractedNotify") = true, Field<BoneAtom>(machine, *p.person, u"SaidWay") = { {}, { 1, 2, 3 }, 1 }, s.root = step, delta(p).place = {}, goes(s);
                Expect(delta(p).place == Vector{ 1, 2, 3 } && in(*p.person, u"ToldBy") == p.mesh, "its person may change it"), yes(*p.mesh, u"bRootMotionExtractedNotify") = false;

                s.moves = false, delta(p) = { quarter, { 1, 2, 3 }, 1 }, goes(s);
                Expect(delta(p).place == Vector{} && same(delta(p).turn, { 0, 0, 0, 1 }) && vector(*p.mesh, u"RootMotionVelocity") == Vector{}, "an animation that moves nothing leaves no way");
                s.moves = true, s.root = step, modes(p, 2, 2, 0), delta(p).place = { 1, 2, 3 }, goes(s);
                Expect(delta(p).place == Vector{} && vector(*p.person, u"Location") == before, "nor one that nobody wants");
            }
            {
                // At once
                Moving s = somebody(0, 0, 0, step);
                Person& p = *s.of;
                const Vector before = vector(*p.person, u"Location");
                delta(p).place = {}, goes(s);
                Expect(Near(vector(*p.person, u"Location"), { before.x - 4, before.y + 3, before.z + 5 }, 0.01f) && delta(p).place == Vector{} && yaw(p) == 0, "the person goes at once");
                modes(p, 0, 1, 0), s.root = step, goes(s);
                Expect(Near(vector(*p.person, u"Location"), { before.x - 4, before.y + 3, before.z + 5 }, 0.01f) && Near(delta(p).place, { -4, 3, 5 }) && byte(*p.mesh, u"PreviousRMM") == 0, "but not in the first moment");
                s.root = { { 0, 0, 0, 1 }, {}, 1 }, delta(p).place = {}, goes(s);
                Expect(Near(vector(*p.person, u"Location"), { before.x - 4, before.y + 3, before.z + 5 }, 0.01f), "nor without a way");
            }
            {
                // They turn
                Moving s = somebody(2, 2, 1, { quarter, { 3, 4, 5 }, 1 });
                Person& p = *s.of;
                const Vector before = vector(*p.person, u"Location");
                Field<Rotator>(machine, *p.person, u"Rotation") = { 0, 60000, 0 }, goes(s);
                Expect(std::abs(yaw(p) - (60000 + 16384 - 65536)) <= 1 && vector(*p.person, u"Location") == before && same(delta(p).turn, quarter), "a person turns as the animation does");
                Expect(yes(*p.person, u"bDesiredRotationSet") == false && Field<Rotator>(machine, *p.person, u"DesiredRotation").yaw == (yaw(p) & 0xFFFF), "and wants to look there");
                matrix(*p.mesh, u"LocalToWorld") = Matrix::FromRotationAndOrigin({ 0, 0, 16384 }, {}); // lies on a side
                for (float& x : matrix(*p.mesh, u"LocalToWorld").m[0])
                    x *= 3;
                const int32_t now = yaw(p);
                modes(p, 2, 2, 2), goes(s);
                Expect((same(delta(p).turn, { 0, kPart, 0, kPart }) || same(delta(p).turn, { 0, -kPart, 0, kPart })) && yaw(p) == now, "the turn is that of the mesh, whatever its size; another kind keeps it");
                yes(*p.person, u"bLockDesiredRotation") = true, Field<Rotator>(machine, *p.person, u"DesiredRotation") = {}, matrix(*p.mesh, u"LocalToWorld") = Matrix::FromRotationAndOrigin({}, {}), modes(p, 2, 2, 1), goes(s);
                Expect(yaw(p) != now && Field<Rotator>(machine, *p.person, u"DesiredRotation") == Rotator{}, "somebody who must look somewhere still does");
                yes(*p.person, u"bLockDesiredRotation") = false;
                const Vector at = vector(*p.person, u"Location");
                modes(p, 0, 0, 1), s.root = step, delta(p).place = {}, goes(s);
                Expect(Near(vector(*p.person, u"Location"), { at.x + 3, at.y + 4, at.z + 5 }, 0.01f), "both at once");
            }
            {
                // On something that moves
                Moving s = somebody(4, 4, 0, step);
                Person& p = *s.of;
                const Vector before = vector(*p.person, u"Location");
                ScriptObject& ground = *p.state.levels[0].actors.back();
                (void)ground;
                delta(p).place = {}, goes(s);
                Expect(vector(*p.person, u"Location") == before && Near(delta(p).place, { -4, 3, 5 }), "who stands on nothing does not go");
                ScriptObject& boat = thing(p, u"Engine.Actor", { 500, 500, 0 }, 10, 10);
                SetBase(machine, p.state, *p.person, &boat, { 0, 0, 1 }, nullptr, {}, false);
                s.root = step, delta(p).place = {}, goes(s);
                const bool loose = vector(*p.person, u"Location") == before;
                yes(*p.person, u"bHardAttach") = true, s.root = step, delta(p).place = {}, goes(s);
                Expect(loose && Near(vector(*p.person, u"Location"), { before.x - 4, before.y + 3, before.z + 5 }, 0.01f) && in(*p.person, u"Base") == &boat && delta(p).place == Vector{}, "who is fixed to something goes on it");
                Field<Rotator>(machine, boat, u"Rotation") = { 0, 16384, 0 }, Field<Rotator>(machine, *p.person, u"Rotation") = { 0, 20000, 0 }, vector(boat, u"Location") = { 90, 40, 0 };
                const auto on = [&](int role, bool fixed) {
                    byte(*p.person, u"Role") = uint8_t(role), yes(*p.person, u"bHardAttach") = fixed;
                    SetBase(machine, p.state, *p.person, nullptr, { 0, 0, 1 }, nullptr, {}, false);
                    vector(*p.person, u"Location") = { 100, 60, 5 }, vector(*p.person, u"RelativeLocation") = {}, Field<Rotator>(machine, *p.person, u"RelativeRotation") = {};
                    SetBase(machine, p.state, *p.person, &boat, { 0, 0, 1 }, nullptr, {}, false);
                    return vector(*p.person, u"RelativeLocation");
                };
                const auto looks = [&] { return std::abs(Field<Rotator>(machine, *p.person, u"RelativeRotation").yaw - 3616) <= 1; };
                Expect(Near(on(3, true), { 20, -10, 5 }) && looks() && Near(on(0, true), { 20, -10, 5 }) && looks(), "who is fixed is where the base sees them");
                Expect(on(1, true) == Vector{} && Near(on(1, false), { 10, 20, 5 }) && looks(), "others keep the way in the world");
                Field<Rotator>(machine, boat, u"Rotation") = {}, Field<Rotator>(machine, *p.person, u"Rotation") = {}, vector(*p.person, u"Location") = { before.x - 4, before.y + 3, before.z + 5 }, yes(*p.person, u"bHardAttach") = true;
                s.root = step, modes(p, 4, 2, 0), goes(s);
                Expect(Near(vector(*p.person, u"Location"), { before.x - 4, before.y + 3, before.z + 5 }, 0.01f) && byte(*p.mesh, u"PreviousRMM") == 4, "but not in the first moment");
            }
            {
                // Another way to move
                Moving s = somebody(1, 1, 0, step);
                Person& p = *s.of;
                const auto are = [&](int mode, int before, int old, int waits) { return byte(*p.mesh, u"RootMotionMode") == mode && byte(*p.mesh, u"PreviousRMM") == before && byte(*p.mesh, u"OldPendingRMM") == old && count(*p.mesh, u"bRMMOneFrameDelay") == waits; };
                byte(*p.mesh, u"PendingRMM") = 2, goes(s);
                const bool waits = are(1, 1, 1, 1);
                yes(*p.mesh, u"bRootMotionModeChangeNotify") = true, in(*p.person, u"ToldBy") = nullptr, goes(s);
                Expect(waits && are(2, 2, 2, 0) && in(*p.person, u"ToldBy") == p.mesh, "an animation that moves somebody has one more moment");
                byte(*p.mesh, u"PendingRMM") = 1, goes(s);
                Expect(are(1, 1, 1, 0), "when it begins there is no need to wait");
            }
            {
                // A curve
                Moving s = somebody(1, 1, 0, step);
                Person& p = *s.of;
                ScriptObject& man = *p.person;
                yes(man, u"bRootMotionFromInterpCurve") = true, real(man, u"RootMotionInterpRate") = 2, real(man, u"RootMotionInterpCurrentTime") = 1, matrix(*p.mesh, u"LocalToWorld") = Matrix::FromRotationAndOrigin({}, {});
                s.moves = true, goes(s);
                Expect(real(man, u"RootMotionInterpCurrentTime") == 2 && !s.moves && delta(p).place == Vector{}, "a curve without points moves nobody");
                const Members curve = Inside(machine, man, u"RootMotionInterpCurve").Inside(u"Curve");
                ScriptArray& points = curve.Get<ScriptArray>(u"Points");
                InsertInArray(curve.ElementOf(u"Points"), points, 0, 2);
                const auto keys = reinterpret_cast<CurvePoint<Vector>*>(points.data);
                keys[1].time = 10, keys[1].value = { 100, 0, 50 };
                delta(p).place = {}, s.moves = false, goes(s); // at 3 of 10
                Expect(s.moves && Near(delta(p).place, { 30, 0, 15 }) && Near(vector(man, u"RootMotionInterpCurveLastValue"), { 30, 0, 15 }), "its way is that of the curve");
                delta(p).place = {}, goes(s);
                Expect(Near(delta(p).place, { 10, 0, 5 }) && Near(vector(man, u"RootMotionInterpCurveLastValue"), { 10, 0, 5 }), "from where it was; the original remembers the step and not the place");
                in(man, u"Mesh") = nullptr, s.moves = false, goes(s);
                Expect(real(man, u"RootMotionInterpCurrentTime") == 4 && delta(p).place == Vector{}, "but only for the person's own mesh");
            }
            {
                // Somebody who shall turn
                Moving s = somebody(0, 0, 1, step);
                ScriptObject& man = *s.of->person;
                ScriptObject& like = make(u"Engine.Pawn");
                const auto turn = [&](const char16_t* n) -> Rotator& { return Field<Rotator>(machine, man, n); };
                const auto wishes = [&](const Rotator& to, bool lock, bool unlocks, float time, bool as_usual) {
                    turn(u"Rotation") = { 100, 65000, 0 }, turn(u"RotationRate") = { 1, 2, 3 };
                    return WishRotation(machine, man, to, lock, unlocks, time, as_usual);
                };
                Expect(wishes({ 100, 65000, 0 }, false, true, 2, true) && !yes(man, u"bDesiredRotationSet") && !yes(man, u"bUnlockWhenReached") && turn(u"RotationRate") == Rotator{ 1, 2, 3 }, "who looks there already need not turn");
                Expect(wishes({ 65636, 1000, -100 }, false, true, 2, true) && yes(man, u"bDesiredRotationSet") && yes(man, u"bUnlockWhenReached") && turn(u"DesiredRotation") == Rotator{ 100, 1000, 65436 } && turn(u"RotationRate") == Rotator{ 0, 768, -50 },
                    "others turn the shorter way in the time that they have");
                Expect(wishes({ 100, 65001, 2 }, false, false, 0, true) && !yes(man, u"bUnlockWhenReached") && turn(u"RotationRate") == Rotator{ 0, 1000, 2000 }, "or in a thousandth of a second");
                man.object_template = &like, Field<Rotator>(machine, like, u"RotationRate") = { 7, 8, 9 };
                Expect(wishes({ 1, 2, 3 }, false, false, -1, false) && turn(u"RotationRate") == Rotator{ 1, 2, 3 } && wishes({ 1, 2, 3 }, false, false, -1, true) && turn(u"RotationRate") == Rotator{ 7, 8, 9 }, "without a time, as fast as they did or as their kind does");
                man.object_template = nullptr;
                Expect(fails([&] { wishes({ 1, 2, 3 }, false, false, -1, true); }, "without a template"), "if it is known");
                Expect(wishes({ 100, 65000, 0 }, true, true, 1, false) && yes(man, u"bDesiredRotationSet") && yes(man, u"bLockDesiredRotation") && !wishes({ 1, 2, 3 }, false, false, 1, false) && turn(u"DesiredRotation") == Rotator{ 100, 65000, 0 }, "a turn can be kept against others");
            }
            {
                Moving s = somebody(0, 0, 1, { quarter, { 3, 4, 5 }, 1 });
                in(*s.of->mesh, u"Owner") = nullptr, goes(s);
                Expect(Near(delta(*s.of).place, { 96, 203, 305 }) && same(delta(*s.of).turn, quarter), "what belongs to nobody moves nobody");
            }
        }
    };
}

int main() { return RunTest<RootMotionTests>(); }
