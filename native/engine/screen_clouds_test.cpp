// The pictures that lie over the screen like clouds, on small packages made here (no game data). The comparison with the original is
// native/parity/script_test.cpp.

#include "screen_clouds.h"

#include "engine.h"
#include "sequences.h"
#include "test_words.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace
{
    using namespace Native;
    using namespace TestPackage;

    int g_failures = 0;
    void Expect(bool ok, const char* what)
    {
        std::printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
        if (!ok)
            g_failures++;
    }

    std::vector<uint8_t> Engine()
    {
        Maker m;
        Builder build{ m };
        const int32_t root = m.Add("Class", "Object", 0);
        Types t{ m, build, root };
        Words words{ t, {} };
        words.Usual(), words.Structure("QWord", "whole: A B");
        t.Class("Object", 0, words("one: Outer name: Name one: Class ObjectArchetype QWord: ObjectFlags"), root);
        t.Class("WorldInfo", t.Class("Actor", root, {}), words("one: Game real: RealTimeSeconds"));
        words.Structure("Number", "name: ParameterName real: ParameterValue"), t.Class("MaterialInstanceConstant", root, words("one: Parent list-Number: ScalarParameterValues"));
        return m.Finish();
    }

    std::vector<uint8_t> Game()
    {
        Maker m;
        Builder build{ m };
        Types t{ m, build, m.Import("Engine", "Object") };
        Words words{ t, {} };
        words.Usual(), words.Structure("Two", "real: X Y");
        words.Structure("CloudInfo", "name: Name real: UpdateTime byte: State flag: bVisible real: Intensity TransitionTime Two: TopLeft BottomRight"), words.Structure("CloudData", "Vector: Position Scale real: Intensity Interp TTime"), words.Structure("Speed", "real: Time Vector: Value");
        const int32_t clouds = With(m, build, words, "CloudManager", t.anything, "list-CloudInfo: Clouds things: CloudComponents real: DefaultTransitionTime",
                                    { { "Initialize", "", "" }, { "Clean", "", "" }, { "ForceCleanAndUnregister", "", "" }, { "Tick", "real: Seconds", "" } });
        words.Structure("ActiveText", "one: Effect Cloud name: CommonName flag: DestroyableAfterEffect"), With(m, build, words, "OnScreenTextManager", clouds, "list-ActiveText: ActiveTexts", { { "Tick", "real: Seconds", "" } });
        const int32_t cloud = t.Class("CloudComponent", t.anything, words("flag: bInterpolationFinished bVisible bFirstInit bSmootherTransitions one: UniqueCloudMat CloudMatInst list-Speed: SpeedHistory Vector: SpeedHistoryAvg real: LastUpdateTime MotionStiffness SpeedHistoryTimeDelta SpeedHistoryLastUpdate SpeedHistoryQueueDuration real: PlaneSizeCoefficient TransitionTime StartTime CloudData: DesiredState CurrentState ActualData Vector: MoveVector LastMoveVector ActScale LastScale"));
        t.Class("PreUICloudComponent", cloud, {}), t.Class("ViewportCloudComponent", cloud, {}), t.Class("SHGameInfo", m.Import("Engine", "Actor"), words("delegates: CleanRequesters"));
        return m.Finish();
    }
}

int main()
{
    std::string error;
    ScriptProgram program;
    for (const auto& [name, bytes] : { std::pair{ u"Engine", Engine() }, std::pair{ u"SHGame", Game() } })
    {
        auto package = Package::Parse(bytes, error);
        if (!package || !program.Add(name, std::move(*package), error))
        {
            std::printf("FAIL: %s\n", error.c_str());
            return 1;
        }
    }
    try
    {
        ObjectWorld world(program);
        ScriptMachine machine(program, world);
        EngineState state;
        RegisterScreenClouds(machine, state);
        using Place = std::array<float, 2>;
        const auto real = [&](ScriptObject& o, const char16_t* n) -> float& { return Field<float>(machine, o, n); };
        const auto vector = [&](ScriptObject& o, const char16_t* n) -> Vector& { return Field<Vector>(machine, o, n); };
        const auto count = [&](ScriptObject& o, const char16_t* n) { return Field<ScriptArray>(machine, o, n).count; };
        const auto same = [](const Vector& a, const Vector& b) { return a.x == b.x && a.y == b.y && a.z == b.z; };
        const auto throws = [](const auto& what, const char* text) {
            try
            {
                what();
            }
            catch (const std::exception& e) // NotWritten or ScriptError
            {
                return std::string(e.what()).find(text) != std::string::npos;
            }
            return false;
        };
        int made = 0;
        const auto make = [&](const char16_t* kind) -> ScriptObject& {
            const std::string number = std::to_string(made++);
            return *world.Create(program.Find(kind), u"thing" + std::u16string(number.begin(), number.end()));
        };
        const auto run = [&](ScriptObject& o, const char16_t* name, float seconds = 0) {
            alignas(16) std::byte block[32]{}, answer[32]{};
            *reinterpret_cast<float*>(block) = seconds;
            machine.Call(o, *machine.FindFunction(o, machine.NameFrom(name)), block, answer);
        };
        ScriptObject &info = make(u"Engine.WorldInfo"), &game = make(u"SHGame.SHGameInfo");
        const auto in_game = [&] { state.world = &info, state.levels.resize(1), state.levels[0].actors = { &info }, Field<ScriptObject*>(machine, info, u"Game") = &game; };
        const auto part = [&](ScriptObject& cloud, const char16_t* which) { return Inside(machine, cloud, which); };

        // One cloud goes from place to place
        {
            ScriptObject& cloud = make(u"SHGame.CloudComponent");
            const auto move = [&](float strength, Place from, Place to, bool at_once) { MoveCloud(machine, state, cloud, strength, from, to, at_once); };
            Expect(throws([&] { move(1, {}, {}, true); }, "without a world"), "clouds are in a world"), in_game();
            real(info, u"RealTimeSeconds") = 7, real(cloud, u"TransitionTime") = 3;
            move(0.25f, { 10, 20 }, { 30, 80 }, true);
            for (const char16_t* which : { u"DesiredState", u"CurrentState" })
                Expect(same(part(cloud, which).Get<Vector>(u"Position"), { 20, 50, 0 }) && same(part(cloud, which).Get<Vector>(u"Scale"), { 20, 60, 0 }) && part(cloud, which).Get<float>(u"Intensity") == 0.25f && part(cloud, which).Get<float>(u"TTime") == 3, "a cloud is there at once");
            Expect(same(part(cloud, u"ActualData").Get<Vector>(u"Position"), { 20, 50, 0 }) && part(cloud, u"ActualData").Get<float>(u"Intensity") == 0 && !Field<bool>(machine, cloud, u"bFirstInit") && real(cloud, u"StartTime") == 7, "in its place, and its strength comes");
            part(cloud, u"ActualData").Get<float>(u"Intensity") = 0.5f, vector(cloud, u"MoveVector") = { 1, 2, 3 }, vector(cloud, u"ActScale") = { 4, 5, 6 };
            move(9, { 0, 0 }, { 2, 2 }, false);
            Expect(part(cloud, u"DesiredState").Get<float>(u"Intensity") == 1 && same(part(cloud, u"DesiredState").Get<Vector>(u"Position"), { 1, 1, 0 }), "the next goal is never stronger than all");
            Expect(part(cloud, u"CurrentState").Get<float>(u"Intensity") == 0.5f && same(part(cloud, u"CurrentState").Get<Vector>(u"Position"), { 20, 50, 0 }) && same(vector(cloud, u"LastMoveVector"), { 1, 2, 3 }) && same(vector(cloud, u"LastScale"), { 4, 5, 6 }), "and it begins where the cloud is now");
            move(-1, {}, {}, false);
            Expect(part(cloud, u"DesiredState").Get<float>(u"Intensity") == 0, "nor weaker than nothing");
        }

        // One goes on its way with every picture
        {
            ScriptObject &cloud = make(u"SHGame.PreUICloudComponent"), &material = make(u"Engine.MaterialInstanceConstant");
            const Members wanted = part(cloud, u"DesiredState"), actual = part(cloud, u"ActualData");
            real(info, u"RealTimeSeconds") = 1, real(cloud, u"TransitionTime") = 2, real(cloud, u"MotionStiffness") = 1, real(cloud, u"SpeedHistoryQueueDuration") = 2, Field<bool>(machine, cloud, u"bVisible") = true;
            wanted.Get<Vector>(u"Position") = { 10, 20, 30 }, wanted.Get<Vector>(u"Scale") = { 2, 4, 6 }, wanted.Get<float>(u"Intensity") = 1, vector(cloud, u"ActScale") = { 1, 2, 3 };
            Expect(!PassCloud(machine, state, cloud) && !PaintOf(machine, cloud, { 1, 1 }, { 1, 1 }) && count(cloud, u"SpeedHistory") == 0, "without its own material nothing happens to it");
            Field<ScriptObject*>(machine, cloud, u"UniqueCloudMat") = &material;
            Expect(!PaintOf(machine, cloud, { 1, 1 }, { 1, 1 }), "one without strength is not painted");
            Expect(throws([&] { PassCloud(machine, state, cloud); }, "without a material"), "it changes a material"), Field<ScriptObject*>(machine, cloud, u"CloudMatInst") = &material;
            actual.Get<Vector>(u"Position") = actual.Get<Vector>(u"Scale") = {}, real(cloud, u"LastUpdateTime") = 0;
            Expect(PassCloud(machine, state, cloud) && same(actual.Get<Vector>(u"Position"), { 5, 10, 15 }) && same(actual.Get<Vector>(u"Scale"), { 1, 2, 3 }) && actual.Get<float>(u"Intensity") == 0.5f, "in half of its time it goes half of its way");
            const Members value = InList(machine, material, u"ScalarParameterValues", Field<ScriptArray>(machine, material, u"ScalarParameterValues"), 0);
            Expect(value.Get<ScriptName>(u"ParameterName") == machine.NameFrom(u"Intensity") && value.Get<float>(u"ParameterValue") == 1 && !Field<bool>(machine, cloud, u"bInterpolationFinished"), "at half of its strength all of it is seen");
            Expect(count(cloud, u"SpeedHistory") == 1 && same(vector(cloud, u"SpeedHistoryAvg"), { 10, 15, 2 }) && !PassCloud(machine, state, cloud) && count(cloud, u"SpeedHistory") == 1, "how fast it was is kept, once for each time");
            real(info, u"RealTimeSeconds") = 2, Field<bool>(machine, cloud, u"bSmootherTransitions") = true, vector(cloud, u"LastMoveVector") = { 8, 8, 8 };
            Expect(PassCloud(machine, state, cloud) && Field<bool>(machine, cloud, u"bInterpolationFinished") && actual.Get<float>(u"Intensity") == 1 && same(actual.Get<Vector>(u"Position"), { 7.5f, 15, 22.5f }), "after all of its time it is done");
            real(info, u"RealTimeSeconds") = 3.5f, Field<bool>(machine, cloud, u"bVisible") = false;
            Expect(!PassCloud(machine, state, cloud) && count(cloud, u"SpeedHistory") == 2 && !PaintOf(machine, cloud, { 1, 1 }, { 1, 1 }), "a hidden one stays where it is, and old speeds are forgotten");
            Field<bool>(machine, cloud, u"bVisible") = true, actual.Get<Vector>(u"Position") = { 0.5f, 0.5f, 0 }, actual.Get<Vector>(u"Scale") = { 0.25f, 0.25f, 0 };
            const auto painted = [&](ScriptObject& one, std::array<float, 2> picture, std::array<float, 2> window, std::array<float, 4> place) {
                const auto is = PaintOf(machine, one, picture, window);
                return is && is->paint == &material && std::array{ is->left, is->top, is->width, is->height } == place;
            };
            Expect(painted(cloud, { 1024, 720 }, { 1280, 720 }, { 256, 258.75f, 512, 202.5f }), "it is painted for a picture that lies square over a wide window");
            ScriptObject& near = make(u"SHGame.ViewportCloudComponent");
            Field<ScriptObject*>(machine, near, u"UniqueCloudMat") = Field<ScriptObject*>(machine, near, u"CloudMatInst") = &material, Field<bool>(machine, near, u"bVisible") = true, real(near, u"TransitionTime") = 1;
            part(near, u"DesiredState").Get<Vector>(u"Position") = { 0.5f, 0.5f, 0 }, part(near, u"DesiredState").Get<Vector>(u"Scale") = { 0.5f, 0.25f, 0 };
            Expect(painted(near, { 1600, 800 }, { 1600, 800 }, { 400, 200, 800, 400 }), "one on the window itself is where it is to be, as high as the window is wide");
            state.drawn_before_interface = { &cloud, &info }, state.drawn_in_view = { &near };
            PassClouds(machine, state);
            Expect(real(near, u"LastUpdateTime") == 3.5f && count(near, u"SpeedHistory") == 0 && real(cloud, u"LastUpdateTime") == 3.5f, "all that are on the screen go on");
            state.drawn_before_interface.clear(), state.drawn_in_view.clear();
        }

        // The one that manages them
        ScriptObject& clouds = make(u"SHGame.CloudManager");
        real(clouds, u"DefaultTransitionTime") = 0.5f;
        const auto adds = [&](const char16_t* list) { ScriptArray& all = Field<ScriptArray>(machine, clouds, list); InsertInArray(ElementOf(machine, clouds, list), all, all.count, 1); return all.count - 1; };
        const auto about = [&](int32_t i) { return InList(machine, clouds, u"Clouds", Field<ScriptArray>(machine, clouds, u"Clouds"), i); };
        const auto puts = [&](const char16_t* kind, const char16_t* name, uint8_t turn, float time) -> ScriptObject& {
            ScriptObject& cloud = make(kind);
            Field<ScriptName>(machine, cloud, u"Name") = machine.NameFrom(name);
            const int32_t at = adds(u"CloudComponents");
            reinterpret_cast<ScriptObject**>(Field<ScriptArray>(machine, clouds, u"CloudComponents").data)[at] = &cloud;
            const Members one = about(adds(u"Clouds"));
            one.Get<ScriptName>(u"Name") = machine.NameFrom(name), one.Get<uint8_t>(u"State") = turn, one.Get<float>(u"UpdateTime") = time, one.Get<bool>(u"bVisible") = true, one.Get<float>(u"Intensity") = 0.75f, one.Get<float>(u"TransitionTime") = 2, one.Get<Place>(u"BottomRight") = { 8, 4 };
            return cloud;
        };
        const auto strength = [&](ScriptObject& cloud) { return part(cloud, u"DesiredState").Get<float>(u"Intensity"); };
        {
            ScriptObject &fog = puts(u"SHGame.PreUICloudComponent", u"Fog", 1, 1), &smoke = puts(u"SHGame.CloudComponent", u"Smoke", 1, 0), &blood = puts(u"SHGame.ViewportCloudComponent", u"Blood", 3, 0);
            about(1).Get<bool>(u"bVisible") = false, about(1).Get<float>(u"TransitionTime") = 0;
            state.drawn_before_interface = { &fog, &info }, state.drawn_in_view = { &blood };
            run(clouds, u"Tick", 0.5f);
            Expect(about(0).Get<uint8_t>(u"State") == 1 && strength(fog) == 0, "a cloud waits for its time");
            Expect(about(1).Get<uint8_t>(u"State") == 2 && strength(smoke) == 0 && real(smoke, u"TransitionTime") == 0.5f && real(smoke, u"PlaneSizeCoefficient") == 1.5f, "one that is not to be seen goes away in the usual time");
            Expect(count(clouds, u"Clouds") == 3, "one that leaves fades first");
            Field<bool>(machine, blood, u"bInterpolationFinished") = true, run(clouds, u"Tick", 0.5f);
            Expect(about(0).Get<uint8_t>(u"State") == 2 && strength(fog) == 0.75f && real(fog, u"TransitionTime") == 2 && same(part(fog, u"DesiredState").Get<Vector>(u"Position"), { 4, 2, 0 }), "then it comes");
            Expect(count(clouds, u"Clouds") == 2 && count(clouds, u"CloudComponents") == 2 && state.drawn_before_interface == std::vector<ScriptObject*>{ &fog, &info } && state.drawn_in_view.empty(), "one that has left is drawn no more");
            const int32_t lost = adds(u"Clouds");
            about(lost).Get<ScriptName>(u"Name") = machine.NameFrom(u"Lost"), about(lost).Get<uint8_t>(u"State") = 1, run(clouds, u"Tick", 1);
            Expect(about(lost).Get<uint8_t>(u"State") == 2, "a cloud without a picture is asked for all the same");
            about(lost).Get<uint8_t>(u"State") = 3;
            Expect(throws([&] { run(clouds, u"Tick", 1); }, "not there"), "but cannot leave");
        }

        // All of them out of sight, and back
        {
            Field<ScriptArray>(machine, clouds, u"Clouds").count = Field<ScriptArray>(machine, clouds, u"CloudComponents").count = 0, state.drawn_before_interface.clear();
            const int32_t at = count(clouds, u"Clouds");
            ScriptObject &mist = puts(u"SHGame.PreUICloudComponent", u"Mist", 2, 0), &dust = puts(u"SHGame.PreUICloudComponent", u"Dust", 3, 0), &rain = puts(u"SHGame.PreUICloudComponent", u"Rain", 2, 0);
            about(at + 2).Get<float>(u"Intensity") = 0;
            state.drawn_before_interface = { &mist, &dust, &rain };
            const auto seen = [&](ScriptObject& o) -> bool& { return Field<bool>(machine, o, u"bVisible"); };
            seen(mist) = seen(dust) = seen(rain) = true;
            ShowClouds(machine, state, clouds, false);
            Expect(!seen(mist) && seen(dust) && seen(rain) && count(clouds, u"Clouds") == 3, "one that stays is hidden, and those that fade go on");
            ShowClouds(machine, state, clouds, true);
            Expect(seen(mist), "it is shown again");
            Field<bool>(machine, dust, u"bInterpolationFinished") = Field<bool>(machine, rain, u"bInterpolationFinished") = true;
            ShowClouds(machine, state, clouds, false);
            Expect(count(clouds, u"Clouds") == 1 && count(clouds, u"CloudComponents") == 1 && state.drawn_before_interface == std::vector<ScriptObject*>{ &mist }, "those that have faded are gone");
            about(adds(u"Clouds")).Get<ScriptName>(u"Name") = machine.NameFrom(u"Lost");
            Expect(throws([&] { ShowClouds(machine, state, clouds, true); }, "not there"), "one that never was cannot go");
            Field<ScriptArray>(machine, clouds, u"Clouds").count = 1, state.drawn_before_interface = { &mist, &info };
        }

        // The game cleans them when it ends
        {
            const auto asked = [&] { return count(game, u"CleanRequesters"); };
            Field<ScriptObject*>(machine, info, u"Game") = &info;
            const bool other = !AskToBeCleaned(machine, state, clouds);
            state.world = nullptr;
            Expect(other && !AskToBeCleaned(machine, state, clouds) && asked() == 0, "only this game does so"), in_game();
            run(clouds, u"Initialize"), run(clouds, u"Initialize");
            const ScriptDelegate* const first = reinterpret_cast<const ScriptDelegate*>(Field<ScriptArray>(machine, game, u"CleanRequesters").data);
            Expect(asked() == 1 && first->object == &clouds && first->function == machine.NameFrom(u"Clean"), "it is asked once"), AskToBeCleaned(machine, state, info);
            run(clouds, u"Clean");
            Expect(count(clouds, u"Clouds") == 0 && count(clouds, u"CloudComponents") == 0 && state.drawn_before_interface == std::vector<ScriptObject*>{ &info } && asked() == 2, "no cloud is left");
            puts(u"SHGame.CloudComponent", u"Smoke", 2, 0), run(clouds, u"ForceCleanAndUnregister"), run(clouds, u"ForceCleanAndUnregister");
            Expect(count(clouds, u"Clouds") == 0 && asked() == 1 && first->object == &info, "or the game need not do it any more");
            state.world = nullptr, run(clouds, u"ForceCleanAndUnregister");
            Expect(asked() == 1, "without a game there is nobody to tell"), in_game();
        }

        ScriptObject& texts = make(u"SHGame.OnScreenTextManager");
        run(texts, u"Tick", 1); // the rest is in level_films_test.cpp
        ScriptArray& active = Field<ScriptArray>(machine, texts, u"ActiveTexts");
        InsertInArray(ElementOf(machine, texts, u"ActiveTexts"), active, 0, 1);
        Expect(throws([&] { run(texts, u"Tick", 1); }, "without an effect"), "a text has an effect");
    }
    catch (const std::exception& e)
    {
        std::printf("FAIL: %s\n", e.what());
        return 1;
    }
    std::printf("%d failures\n", g_failures);
    return g_failures != 0;
}
