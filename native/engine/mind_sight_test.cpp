// Whom the engine's own controllers see and hear (sight.h), and how they turn (controller_turn.h). With made-up people and no game data.
// The comparison with the original is native/parity/script_test.cpp.

#include "controller_turn.h"
#include "mind_world.h"
#include "sight.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>

namespace
{
    using namespace MindTest;

    struct Test : BehavingWorld
    {
        ScriptObject *foe = nullptr, *his = nullptr; // somebody at the origin who looks along x, and their controller

        Test()
        {
            RegisterSight(machine, state), state.scene = 1;
            his = &Make(u"SHGame.SHAIController"), foe = &Body(u"SHGame.SHPawn", his, { 0, 0, 0 }), Body(u"SHGame.SHPlayerPawn", player, { 500, 0, 0 });
            Real(*foe, u"SightRadius") = 1000, Real(*foe, u"PeripheralVision") = 0.5f, Real(*foe, u"BaseEyeHeight") = 60;
            In(*info, u"ControllerList") = player, In(*player, u"NextController") = his;
        }
        ScriptObject& Body(const char16_t* kind, ScriptObject* controller, const Vector& at)
        {
            ScriptObject& one = std::u16string(kind) == u"SHGame.SHPlayerPawn" ? *murphy : Person(kind);
            Stand(one, at, 34, 80), In(one, u"CylinderComponent") = In(one, u"CollisionComponent"), Move(one, at), In(one, u"Controller") = controller, In(*controller, u"Pawn") = &one, In(one, u"WorldInfo") = In(*controller, u"WorldInfo") = info, Byte(*controller, u"Role") = 3;
            return one;
        }
        void Move(ScriptObject& who, const Vector& to) { Way(who, u"Location") = to, AttachComponent(machine, state, *In(who, u"CollisionComponent"), &who, ActorToWorld(machine, who)), Put(who, u"Components", { In(who, u"CollisionComponent") }); }
        bool Sees(ScriptObject* what, bool quick = false, const Vector* from = nullptr) { return SeesActor(machine, state, *his, what, quick, from); }
        bool Called(const char* what, ScriptObject* of = nullptr) // whether a script that does nothing was called since the last time
        {
            return std::exchange(machine.FindFunction(of ? *of : *his, Name(std::u16string(what, what + std::strlen(what)).c_str()))->ready, false);
        }

        void Eyes()
        {
            Expect(!Sees(nullptr) && Sees(murphy) && SeesPawn(machine, state, *his, murphy, false), "somebody in front");
            Move(*murphy, { -500, 0, 0 });
            const bool behind = SeesPawn(machine, state, *his, murphy, false);
            Move(*murphy, { 1500, 0, 0 });
            Expect(!behind && !SeesPawn(machine, state, *his, murphy, false) && !SeesPawn(machine, state, *his, nullptr, false), "not behind, and not too far away");
            In(*his, u"Enemy") = murphy;
            Expect(SeesPawn(machine, state, *his, murphy, true), "but an enemy anywhere");
            In(*his, u"Enemy") = nullptr, Move(*murphy, { 500, 0, 0 });
            // What is in between: a wall as wide as somebody
            ScriptObject& wall = Wall({ 250, 0, 0 });
            const Vector high{ 0, 0, 900 };
            Real(*In(wall, u"CollisionComponent"), u"CollisionRadius") = 60, Real(*In(wall, u"CollisionComponent"), u"CollisionHeight") = 100, Move(wall, { 250, 0, 0 });
            const bool hidden = !Sees(murphy);
            Expect(hidden && Sees(murphy, false, &high), "a wall is in the way, but not from above");
            In(*his, u"Enemy") = murphy;
            const bool enemy = !Sees(murphy);
            Real(*In(wall, u"CollisionComponent"), u"CollisionRadius") = 4, Move(wall, { 250, 0, 0 });
            const bool beside = Sees(murphy);
            Yes(*his, u"bSkipExtraLOSChecks") = true;
            Expect(enemy && beside && !Sees(murphy), "their sides are enough, if anybody looks at those");
            In(*his, u"Enemy") = nullptr, Yes(*his, u"bSkipExtraLOSChecks") = false, Yes(*his, u"bLOSflag") = false;
            Expect(Sees(murphy) && !Sees(murphy, true), "in a hurry only every other time");
            Yes(*his, u"bLOSflag") = true;
            Expect(Sees(murphy, true), "namely this time");
            Real(*In(wall, u"CollisionComponent"), u"CollisionHeight") = 65, Real(*In(wall, u"CollisionComponent"), u"CollisionRadius") = 60, Move(wall, { 250, 0, 0 });
            Expect(Sees(murphy), "or over it");
            Real(*In(wall, u"CollisionComponent"), u"CollisionHeight") = 3000, Real(*In(wall, u"CollisionComponent"), u"CollisionRadius") = 4, Move(wall, { 250, 0, 0 });
            Move(*murphy, { 4500, 0, 0 });
            const bool far_away = !Sees(murphy);
            Move(*murphy, { 9000, 0, 0 });
            Expect(far_away && !Sees(murphy), "nobody looks that closely far away");
            // Things that are not people are looked at from fewer sides
            ScriptObject& thing = Make(u"Engine.Actor");
            Way(thing, u"Location") = { 500, 0, 0 };
            Expect(!Sees(&thing), "a thing without a shape");
        }

        void Chances()
        {
            Yes(*his, u"bSlowerZAcquire") = true;
            int32_t seen = 0;
            for (int32_t i = 0; i < 400; i++)
                seen += SeesPawn(machine, state, *his, murphy, true);
            Expect(seen > 20 && seen < 200, "farther away they are noticed less often");
            Move(*murphy, { 500, 0, 300 });
            int32_t higher = 0;
            for (int32_t i = 0; i < 400; i++)
                higher += SeesPawn(machine, state, *his, murphy, true);
            Expect(higher < seen, "even less often when they are higher up");
        }

        void Showing()
        {
            const auto shows = [&] {
                Move(*murphy, { 60, 0, 0 }), ShowPawn(machine, state, *player);
                return Called("SeePlayer");
            };
            Real(*his, u"SightCounter") = -1;
            Expect(shows() && !Called("SeeMonster"), "they see the player");
            Real(*his, u"SightCounter") = 1;
            const bool rests = !shows();
            Real(*his, u"SightCounter") = -1, In(*player, u"Pawn") = nullptr;
            const bool nobody = !shows();
            In(*player, u"Pawn") = murphy, Yes(*game, u"bTeamGame") = true;
            const bool no_team = shows();
            ScriptObject &a = Make(u"Engine.PlayerReplicationInfo"), &b = Make(u"Engine.PlayerReplicationInfo");
            In(*player, u"PlayerReplicationInfo") = &a, In(*his, u"PlayerReplicationInfo") = &b, In(a, u"Team") = In(b, u"Team") = info;
            const bool same_team = !shows();
            Yes(*his, u"bSeeFriendly") = true;
            Expect(rests && nobody && no_team && same_team && shows(), "only when they look, and not friends");
            // The other way round
            ScriptObject &third = Make(u"SHGame.SHAIController");
            Body(u"SHGame.SHPawn", &third, { 60, 0, 0 }), Move(*murphy, { 0, 900, 0 }), In(*his, u"NextController") = &third, Real(third, u"SightCounter") = -1, Yes(*his, u"bIsPlayer") = true, Yes(*player, u"bIsPlayer") = false;
            ShowPawn(machine, state, third);
            const bool monster = Called("SeeMonster");
            Yes(*his, u"bIsPlayer") = false, ShowPawn(machine, state, third);
            Expect(monster && !Called("SeeMonster"), "others are monsters to them");
        }

        void Ears()
        {
            Real(*foe, u"HearingThreshold") = 600, Real(*foe, u"EyeHeight") = 60, In(*murphy, u"Instigator") = murphy;
            const auto hears = [&](float loud) { return HearNoise(machine, state, *his, *murphy, loud, Name(u"Step")), Called("HearNoise"); };
            Expect(hears(1) && !hears(0.5f), "a noise that is loud enough");
            Real(*foe, u"Alertness") = 1;
            const bool alert = hears(0.5f);
            Real(*foe, u"Alertness") = -2;
            Expect(alert && !hears(100), "it depends on how alert they are");
            Real(*foe, u"Alertness") = 0, Yes(*foe, u"bLOSHearing") = Yes(*foe, u"bMuffledHearing") = true;
            Expect(hears(1) && hears(9), "with nothing in between");
            Wall({ 250, 0, 0 });
            const bool near_wall = !hears(1);
            Yes(*foe, u"bLOSHearing") = false;
            Expect(near_wall && !hears(1), "but not through a wall");
            In(*murphy, u"Instigator") = nullptr;
            Expect(!hears(9), "nobody makes a noise");
            // Somebody who is no enemy of the title's own kind hears through walls
            ScriptObject& plain = Make(u"Engine.Controller");
            In(*murphy, u"Instigator") = murphy, In(plain, u"Pawn") = foe, HearNoise(machine, state, plain, *murphy, 1, {});
            Expect(Called("HearNoise", &plain), "others hear through it");
        }

        void Turning()
        {
            const Members looks = Inside(machine, *his, u"FocalPosition");
            Byte(*foe, u"Physics") = 1, Real(*his, u"SightCounter") = 5, Real(*his, u"SightCounterInterval") = 1;
            const auto turn = [&] { return WatchAndTurn(machine, state, *his, 0.25f), Of<Rotator>(*foe, u"DesiredRotation"); };
            turn();
            Expect(Real(*his, u"SightCounter") == 4.75f && Of<Rotator>(*foe, u"DesiredRotation").yaw == 0, "they look at nothing");
            Move(*murphy, { 0, 500, 0 }), In(*his, u"Focus") = murphy;
            Expect(std::abs(turn().yaw - 16384) < 2 && looks.Get<Vector>(u"Position") == Vector{ 0, 500, 0 }, "they turn to what they look at");
            Move(*murphy, { 0, 500, 500 });
            const bool flat = turn().pitch == 0;
            In(*his, u"MoveTarget") = murphy;
            Expect(flat && std::abs(turn().pitch - 8192) < 2, "up only to somebody they walk to");
            Yes(*foe, u"bDesiredRotationSet") = true, Move(*murphy, { 500, 0, 0 });
            const bool fixed = std::abs(turn().yaw - 16384) < 2;
            Yes(*foe, u"bDesiredRotationSet") = false, Yes(*foe, u"bRollToDesired") = true;
            Expect(fixed && std::abs(turn().yaw - 16384) < 2, "unless something else turns them");
            Yes(*foe, u"bRollToDesired") = false;
            // Whoever swims goes where they look
            Byte(*foe, u"Physics") = 3, Real(*foe, u"AccelRate") = 100, turn();
            const bool swims = std::fabs(Way(*foe, u"Acceleration").x - 100) < 1;
            Byte(*foe, u"Physics") = 4, In(*his, u"MoveTarget") = info;
            Expect(swims && Refused([&] { turn(); }, "flies to one thing"), "swimming, and what is not written");
            // Along the way between two points
            ScriptObject &from = Make(u"Engine.NavigationPoint"), &to = Make(u"Engine.NavigationPoint"), &path = Make(u"Engine.ReachSpec");
            Byte(*foe, u"Physics") = 1, Way(*foe, u"Velocity") = { 1, 0, 0 }, Way(from, u"Location") = { 0, 100, 0 }, Way(to, u"Location") = { 0, 300, 0 };
            In(*his, u"Focus") = In(*his, u"MoveTarget") = &to, In(*his, u"CurrentPath") = &path, In(path, u"Start") = &from, turn();
            const bool along = looks.Get<Vector>(u"Position") == Vector{ 0, 200, 0 };
            Byte(*foe, u"Physics") = 3, Yes(*his, u"bAdjusting") = true, Inside(machine, *his, u"AdjustPosition").Get<Vector>(u"Position") = { 7, 8, 9 }, turn();
            Expect(along && looks.Get<Vector>(u"Position") == Vector{ 7, 8, 9 }, "along a way");
            // Whom they fight is out of sight
            Real(*his, u"SightCounter") = -0.5f, In(*his, u"Enemy") = murphy, Move(*murphy, { 500, 0, 0 }), In(*his, u"Focus") = nullptr, turn();
            const bool visible = !Called("EnemyNotVisible") && Real(*his, u"SightCounter") >= 0;
            ScriptObject& wall = Wall({ 250, 0, 0 });
            Real(*In(wall, u"CollisionComponent"), u"CollisionRadius") = 100, Move(wall, { 250, 0, 0 }), Real(*his, u"SightCounter") = -0.5f, turn();
            Expect(visible && Called("EnemyNotVisible"), "they hear when their enemy is out of sight");
        }

        void Moving() // places that move with something
        {
            const Members place = Inside(machine, *his, u"DestinationPosition");
            ScriptObject& ship = Make(u"Engine.Actor");
            Way(ship, u"Location") = { 100, 0, 0 }, Of<Rotator>(ship, u"Rotation") = { 0, 16384, 0 };
            SetBasedPlace(machine, place, &ship, { 100, 50, 7 });
            const auto near = [](const Vector& a, const Vector& b) { return std::fabs(a.x - b.x) + std::fabs(a.y - b.y) + std::fabs(a.z - b.z) < 0.01f; };
            Expect(near(place.Get<Vector>(u"Position"), { 50, 0, 7 }) && BasedPlace(machine, place) == Vector{ 100, 50, 7 }, "as the ship sees it");
            Way(ship, u"Location") = { 200, 0, 0 }, Of<Rotator>(ship, u"Rotation") = {};
            Expect(near(BasedPlace(machine, place), { 250, 0, 7 }), "and it moves along");
            Yes(ship, u"bStatic") = true, SetBasedPlace(machine, place, &ship, { 1, 2, 3 });
            const bool fixed = !place.Get<ScriptObject*>(u"Base") && BasedPlace(machine, place) == Vector{ 1, 2, 3 };
            SetBasedPlace(machine, place, &ship, {});
            Expect(fixed && place.Get<Vector>(u"Position") == Vector{}, "not with what never moves");
        }
    };
}

int main()
{
    int failures = 0;
    for (void (Test::*const part)() : { &Test::Eyes, &Test::Chances, &Test::Showing, &Test::Ears, &Test::Turning, &Test::Moving })
        try
        {
            Test t; // each begins anew
            (t.*part)();
            failures += t.failures;
        }
        catch (const std::exception& e)
        {
            std::printf("FAIL: %s\n", e.what());
            failures++;
        }
    std::printf("%d failures\n", failures);
    return failures ? 1 : 0;
}
