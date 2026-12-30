// Police cars that look for the player (police_cars.h), with things made here and no game data. The comparison with the original is native/parity/police_parity.inl.

#include "mind_world.h"
#include "police_cars.h"

#include <cmath>

namespace
{
    using namespace MindTest;

    struct Test : MindWorld
    {
        enum State : uint8_t { kLeft, kRight, kSees, kLast };
        ScriptObject *car = nullptr, *bones = nullptr, *shape = nullptr, *noises = nullptr, *paint = nullptr, *base = nullptr, *event = nullptr, *film = nullptr, *ears = nullptr;

        uint8_t Lamp() { return Byte(*car, u"SearchLightState"); }
        void Tick(float seconds = 0.1f) { TickPoliceCar(machine, state, *car, seconds); }
        bool Sounds(const char16_t* name)
        {
            for (const EngineState::SocketEffect& e : state.socket_effects[noises])
                if (Of<ScriptName>(*e.what, u"DataName") == Name(name))
                    return e.ticks;
            return false;
        }
        int Hurt() { return Count(*ears, u"m_OtherRequests"); } // how often somebody was
        void Fades(float how) // how much of the paint is gone
        {
            ScriptArray& all = List(*paint, u"ScalarParameterValues");
            const Members one = all.count ? InList(machine, *paint, u"ScalarParameterValues", all, 0) : More(*paint, u"ScalarParameterValues");
            one.Get<ScriptName>(u"ParameterName") = Name(u"codeDissolveRatio"), one.Get<float>(u"ParameterValue") = how;
        }

        Test()
        {
            RegisterPoliceCars(machine, state);
            Yes(*info, u"bBegunPlay") = true;
            car = &Make(u"SHGame.SHPoliceCarBase"), bones = &Make(u"Engine.SkeletalMeshComponent"), shape = &Make(u"Engine.SkeletalMesh"), noises = &Make(u"SHGame.SocketDataInstanceComponent");
            base = &Make(u"Engine.MaterialInstanceConstant"), paint = &Make(u"Engine.MaterialInstanceConstant"), event = &Make(u"SHGame.SeqEvent_PoliceCar_PlayerLocked"), film = &Make(u"Engine.SeqAct_Interp");
            In(*car, u"SkeletalMeshComponent") = bones, In(*bones, u"SkeletalMesh") = shape, In(*bones, u"Owner") = car, In(*car, u"WorldInfo") = info, In(*car, u"SocketDataInstances") = noises;
            In(*noises, u"Owner") = car, In(*noises, u"SkeletalMesh") = bones, In(*paint, u"Parent") = base, Of<ScriptName>(*paint, u"Name") = Name(u"Paint"), Put(*bones, u"Materials", { nullptr, paint });
            In(*car, u"CarMaterialBase") = base, Whole(*car, u"CarMaterialInstanceIdx") = -1;

            // What its points have, which it finds by itself
            ScriptObject& socket = Make(u"SHGame.SHSkeletalMeshDataSocket");
            std::vector<ScriptObject*> all;
            for (const char16_t* const name : { u"Driving", u"Idling", u"Siren" })
                all.push_back(&Make(u"SHGame.SocketData_ParticleSoundEffect")), Of<ScriptName>(*all.back(), u"DataName") = Name(name), Real(*all.back(), u"DelayMin") = Real(*all.back(), u"DelayMax") = 100;
            Put(socket, u"SocketData", all), Put(*shape, u"Sockets", { nullptr, &Make(u"Engine.SkeletalMeshSocket"), &socket });

            Put(*car, u"GeneratedEvents", { event }), Yes(*event, u"bEnabled") = true;
            ScriptObject& graph = Make(u"Engine.Sequence");
            In(*event, u"ParentSequence") = &graph, Yes(graph, u"bEnabled") = true;
            for (const auto& [name, value] : { std::pair(u"SideAngle", 90.0f), { u"TargetFollowRate", 1.0f }, { u"MinPlayerDistance", 100.0f }, { u"SearchConeRadius", 1000.0f }, { u"SearchConeAngle", 30.0f }, { u"InterpActionStopRate", 2.0f },
                                               { u"PlayerVisibilityThreshold", 45.0f }, { u"PlayerVisibilitySmoothRate", 3.0f } })
                Real(*car, name) = value;
            for (const char16_t* const time : { u"SideSearchTime", u"LastSearchTime" })
                Inside(machine, *car, time).Get<float>(u"m_Value") = 2;

            // What others run into: a cylinder at its place
            ScriptObject& front = Make(u"Engine.Actor");
            Stand(front, { 0, 0, 0 }, 100, 100), In(*car, u"CollisionComponent") = In(front, u"CollisionComponent");

            // Who is hurt hears of it by a service, which has no name as long as the request names none
            ears = &Service(u"None", u"SHGameAI.SHAIServiceInput");

            // The player is behind it, far away
            Way(*murphy, u"Location") = { -5000, 0, 0 };
            ScriptObject& around = Make(u"Engine.CylinderComponent");
            Real(around, u"CollisionRadius") = 20, Real(around, u"CollisionHeight") = 80, In(*murphy, u"CylinderComponent") = &around;
        }

        void Preparing()
        {
            machine.Tell(*car, u"AttachSocketDataInstances");
            Expect(state.socket_effects[noises].size() == 3 && Way(*car, u"CurrentLightVector") == Vector{ 1, 0, 0 } && Way(*car, u"DesiredLightVector") == Vector{ 1, 0, 0 }, "a car has its noises and looks ahead");
            Expect(Whole(*car, u"CarMaterialInstanceIdx") == 1 && Of<ScriptName>(*car, u"CarMaterialInstanceName") == Name(u"Paint"), "and knows its paint");
            ScriptObject &data = Make(u"Engine.InterpData"), &group = Make(u"Engine.InterpGroup");
            In(*film, u"InterpData") = &data, Put(data, u"InterpGroups", { &group }), Put(group, u"InterpTracks", { nullptr });
            machine.Tell(*car, u"InternalInterpolationStarted", film, static_cast<ScriptObject*>(nullptr));
            const bool no = !In(*car, u"InterpAction");
            Put(group, u"InterpTracks", { nullptr, &Make(u"Engine.InterpTrackAnimControl") });
            machine.Tell(*car, u"InternalInterpolationStarted", film, static_cast<ScriptObject*>(nullptr));
            Expect(no && In(*car, u"InterpAction") == film && Real(*film, u"PlayRate") == 1, "a film that moves it takes it");
            machine.Tell(*car, u"InternalInterpolationFinished", car);
            const bool still = In(*car, u"InterpAction") == film;
            machine.Tell(*car, u"InternalInterpolationFinished", film);
            Expect(still && !In(*car, u"InterpAction"), "until that film ends");
            In(*film, u"InterpData") = nullptr;
            Expect(Refused([&] { PoliceCarInFilm(machine, *car, *film); }), "a film has something in it");
            In(*bones, u"SkeletalMesh") = nullptr, state.socket_effects.clear(), PreparePoliceCar(machine, state, *car), Tick();
            Expect(state.socket_effects.empty() && !In(*car, u"PlayerPawn"), "one that nobody sees does nothing");
        }

        void Searching()
        {
            PreparePoliceCar(machine, state, *car), Fades(0), In(*car, u"InterpAction") = film;
            Tick();
            const Vector to = Way(*car, u"DesiredLightVector");
            Expect(In(*car, u"PlayerPawn") == murphy && Sounds(u"Driving") && !Sounds(u"Siren") && Yes(*car, u"CarIsVisible"), "it drives and can be heard");
            Expect(Lamp() == kRight && std::fabs(to.y - 1) < 1e-2f && Real(*car, u"SearchLightStateTimer") == 2 && Way(*car, u"CurrentLightVector").y > 0.1f, "the lamp turns to one side");
            Expect(std::fabs(Real(*film, u"PlayRate") - 0.2f) < 1e-6f, "it gets faster");
            for (int i = 0; i < 10; i++)
                Tick();
            const bool top = Real(*car, u"MatinePlayRate") == 1 && Lamp() == kRight;
            for (int i = 0; i < 12; i++)
                Tick();
            Expect(top && Lamp() == kLeft && std::fabs(Way(*car, u"DesiredLightVector").y + 1) < 1e-2f, "then to the other");
            Fades(0.5f), Real(*car, u"SearchLightStateTimer") = 1, Tick();
            Expect(!Sounds(u"Driving") && !Yes(*car, u"CarIsVisible") && Real(*car, u"SearchLightStateTimer") == 1, "one that fades away stops looking, and is quiet");
            Fades(0), Of<ScriptName>(*paint, u"Name") = Name(u"Other"), Tick();
            Expect(Of<ScriptName>(*car, u"CarMaterialInstanceName") == Name(u"Other") && Lamp() == kLeft && Real(*car, u"SearchLightStateTimer") < 1, "it may be painted anew");
            Put(*bones, u"Materials", {});
            Expect(Refused([&] { Tick(); }, "without its paint"), "but not without any");
        }

        void Seeing()
        {
            PreparePoliceCar(machine, state, *car), Fades(0), Real(*car, u"InterpActionStopRate") = 0;
            Way(*murphy, u"Location") = { 500, 0, 200 };
            Tick();
            const bool not_yet = Lamp() == kRight && std::fabs(Real(*car, u"CurrentPlayerVisibility") - 30) < 1e-3f;
            Way(*car, u"CurrentLightVector") = { 1, 0, 0 }, Tick();
            Expect(not_yet && Lamp() == kSees && Real(*car, u"SearchLightStateTimer") == 0 && std::fabs(Real(*car, u"CurrentPlayerVisibility") - 51) < 1e-3f, "after a while it sees somebody in its light");
            Expect(Whole(*event, u"TriggerCount") == 1 && !Sounds(u"Driving") && Sounds(u"Idling") && Sounds(u"Siren"), "it tells the level, stops, and its siren sounds");
            Tick();
            Expect(Lamp() == kSees && !Yes(*car, u"InterpActionPlay") && std::fabs(Way(*car, u"DesiredLightVector").x - 1) < 1e-3f, "its lamp follows them");
            Way(*murphy, u"Location") = { -500, 0, 200 }, Tick();
            Expect(Lamp() == kLast && Real(*car, u"SearchLightStateTimer") == 2 && Way(*car, u"DesiredLightVector").x < -0.9f, "it looks where they went");
            Way(*murphy, u"Location") = { 50, 0, 200 }, Tick();
            Expect(Lamp() == kSees && Whole(*event, u"TriggerCount") == 1, "who is very near is seen again");
            Way(*murphy, u"Location") = { -5000, 0, 200 }, Tick(), Tick(1), Tick(1);
            Expect(Lamp() == kRight && Whole(*event, u"TriggerCount") == 2 && Sounds(u"Driving") && !Sounds(u"Siren"), "after some time it gives up, says so, and drives on");
            Way(*murphy, u"Location") = { 500, 0, 200 }, Way(*car, u"CurrentLightVector") = { 0, 1, 0 }, Real(*car, u"CurrentPlayerVisibility") = 100, Tick();
            Expect(Lamp() == kRight, "who is not in the light is not seen");
            Byte(*car, u"SearchLightState") = 9, Tick();
            Expect(Lamp() == 9, "a lamp that does nothing");
        }

        void Hitting()
        {
            PreparePoliceCar(machine, state, *car), Fades(0);
            Real(*car, u"MatinePlayRate") = 0.2f, Real(*car, u"InterpActionStopRate") = 0;
            Way(*murphy, u"Location") = { 90, 0, 0 };
            Tick();
            Expect(Yes(*car, u"PlayerCollision") && Real(*car, u"CurrentPlayerVisibility") == 100 && Lamp() == kSees && Hurt() == 1, "somebody in front of it is hit, and seen");
            Tick();
            Expect(Hurt() == 1, "but only once");
            Way(*murphy, u"Location") = { -5000, 0, 0 }, Tick();
            Expect(!Yes(*car, u"PlayerCollision"), "until they are away");
            PoliceCarMeets(machine, state, *car, { car, nullptr, 0 });
            const bool others = Hurt() == 1;
            PoliceCarMeets(machine, state, *car, { murphy, nullptr, 0 });
            const bool hit = Hurt() == 2;
            Real(*car, u"MatinePlayRate") = 0, PoliceCarMeets(machine, state, *car, { murphy, nullptr, 0 });
            Expect(others && hit && Hurt() == 2, "whom it runs into is hurt, if it is the player and it drives");
            Real(*car, u"MatinePlayRate") = 1, In(*car, u"PlayerPawn") = nullptr;
            Expect(Refused([&] { PoliceCarMeets(machine, state, *car, {}); }), "nobody cannot be run over");
        }
    };
}

int main()
{
    int failures = 0;
    for (void (Test::*const part)() : { &Test::Preparing, &Test::Searching, &Test::Seeing, &Test::Hitting })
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
