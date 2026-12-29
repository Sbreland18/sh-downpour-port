// Small steps of event graphs that few levels use, on small packages made here (no game data). The comparison with the original is
// native/parity/script_test.cpp; the one that links two people's health is in orders_test.cpp.

#include "sequences.h"
#include "small_steps.h"
#include "test_words.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <deque>
#include <functional>
#include <initializer_list>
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

    // A package of classes: `make` gets a function that adds one
    std::vector<uint8_t> Classes(const std::function<void(Maker&, Builder&, Words&, const std::function<int32_t(const char*, int32_t, const std::string&)>&)>& make)
    {
        Maker m;
        Builder build{ m };
        Types t{ m, build, m.Import("Engine", "Object") };
        Words words{ t, {} };
        words.Usual();
        make(m, build, words, [&](const char* name, int32_t parent, const std::string& members) { return t.Class(name, parent ? parent : t.anything, words(members)); });
        return m.Finish();
    }

    std::vector<uint8_t> Engine()
    {
        Maker m;
        Builder build{ m };
        const int32_t root = m.Add("Class", "Object", 0);
        Types t{ m, build, root };
        Words words{ t, {} };
        words.Usual(), words.Structure("QWord", "whole: A B");
        const auto cls = [&](const char* name, int32_t parent, const std::string& members, int32_t object = 0) { return t.Class(name, parent, words(members), object); };
        cls("Object", 0, "one: Outer name: Name one: Class ObjectArchetype QWord: ObjectFlags", root);
        const int32_t actor = cls("Actor", root, "Vector: Location flag: bDeleteMe");
        cls("WorldInfo", actor, "one: Game ControllerList real: TimeSeconds"), cls("Pawn", actor, "whole: Health"), cls("PlayerController", cls("Controller", actor, "one: Pawn NextController"), "one: PlayerInput");
        words.Structure("SeqOpInputLink", "flag: bHasImpulse"), words.Structure("SeqOpOutputLink", "flag: bHasImpulse bDisabled text: LinkDesc"), words.Structure("SeqVarLink", "one: ExpectedType text: LinkDesc things: LinkedVariables name: PropertyName flag: bModifiesLinkedObject bAllowAnyType");
        cls("SequenceOp", root, "list-SeqOpInputLink: InputLinks list-SeqOpOutputLink: OutputLinks list-SeqVarLink: VariableLinks things: Targets flag: bCallHandler name: HandlerName whole: PlayerIndex");
        return m.Finish();
    }

    std::vector<uint8_t> Controls()
    {
        return Classes([](Maker& m, Builder&, Words&, const auto& cls) {
            const int32_t layer = cls("InputLayer", 0, "name: Name names: Disablers flag: bEnabled bIsDirty");
            cls("OurInputController", m.Import("Engine", "PlayerController"), ""), cls("OurPlayerInput", 0, "one: Layers flag: bIsDirty"), cls("InputLayers", 0, "things: Layers"), cls("InputLayer_Game", layer, "");
            cls("SeqAct_ActivateInputLayer", m.Import("Engine", "SequenceOp"), "name: LayerName");
        });
    }

    std::vector<uint8_t> Rewards()
    {
        return Classes([](Maker& m, Builder&, Words& words, const auto& cls) {
            words.Structure("OurAchievementInfo", "whole: Id byte: State");
            cls("OurAchievement", 0, ""), cls("OurAchievements", 0, "list-OurAchievementInfo: Achievements"), cls("Other", 0, "");
            cls("SeqAct_OurAchievementUnlock", m.Import("Engine", "SequenceOp"), "one: Achievement");
        });
    }

    constexpr std::pair<const char*, int32_t> kRewards[] = { { "NowYouAreCooking", 1 }, { "OutOfTheFryingPan", 2 }, { "GoingOffTheRails", 3 }, { "FoundAFriend", 4 }, { "WhateverDoesNotKillYou", 5 }, { "AshesAshes", 6 }, { "BrokenCycle", 7 },
        { "NoTurningBack", 8 }, { "EndingA", 9 }, { "EndingB", 11 }, { "EndingC", 10 }, { "EndingD", 12 }, { "EndingE", 13 }, { "CapitalPunishment", 14 }, { "GoodBehavior", 15 }, { "SilentHillTourGuide", 16 }, { "UselessTrinkets", 17 }, { "Birdman", 18 },
        { "CallingAllCars", 20 }, { "NeighborhoodWatch", 22 }, { "ArtAppreciation", 23 }, { "SilentAlarm", 24 }, { "WillWorkForFood", 25 }, { "CuttingRoomFloor", 26 }, { "TurnBackTime", 27 }, { "WhatIsYourSign", 29 }, { "TelltaleHeart", 30 }, { "DustToDust", 31 },
        { "LongWalkShortPier", 32 }, { "SpotTheDifference", 33 }, { "SilenceIsGolden", 34 }, { "ShadowBoxer", 35 }, { "PinataParty", 36 }, { "Lockdown", 37 }, { "TheBiggerTheyAre", 38 }, { "FightOrFlight", 39 }, { "SilentHillHistoricSociety", 42 },
        { "StayOfExecution", 43 }, { "GunControl", 44 }, { "Hypochondriac", 45 }, { "PuzzleMaster", 46 } };

    std::vector<uint8_t> Game()
    {
        return Classes([](Maker& m, Builder& build, Words& words, const auto& cls) {
            const int32_t actor = m.Import("Engine", "Actor"), step = m.Import("Engine", "SequenceOp");
            words.Structure("Bits", "whole: High Low"), words.Structure("Times", "real: First Least Most");
            cls("Radio", 0, "whole: CurrentTrackListIndex");
            cls("Wheelman", cls("SHPawn", m.Import("Engine", "Pawn"), "flag: m_Other m_Detectable Bits: m_PawnState"), "");
            const int32_t entity = cls("EntityBase", actor, "flag: m_WasLoaded m_IsEnabled one: m_MapComponent");
            cls("SHMapComponent", 0, "byte: ZOrder Visibility"), cls("ObjectCaster", entity, "Times: m_LoopData flag: m_LoopInProgress m_Valid real: m_TimeToCast");
            words.Structure("ObjectiveRecord", "name: TitleId TextID"), cls("SHObjective", actor, "ObjectiveRecord: Record");
            const int32_t book = cls("BookBase", 0, "name: Identifier things: Contents"), page = cls("DiaryContent", 0, "name: Identifier");
            cls("DiaryBook", book, ""), cls("BookCase", 0, "things: Books one: CurrentBook"), cls("Objectives", page, "list-ObjectiveRecord: Records"), cls("SHGameInfo", actor, "one: BookCase texts: CurrentPawnClasses");
            const int32_t reward = cls("SHAchievement", m.Import("OurGameOnlineSubsystem", "OurAchievement"), "");
            for (const auto& [name, number] : kRewards)
            {
                static std::deque<std::string> kept;
                cls(kept.emplace_back(std::string("SHAchievement_") + name).c_str(), reward, "");
            }
            words.Structure("LinkGroup", "text: m_Name whole: m_ILinkFirst m_ILinksNum m_OLinkFirst m_OLinksNum");
            // Something that says when a step tells it something
            const int32_t witness = m.Add("Class", "Witness", 0), told = build.Add(witness, "Told", 0, kDefined | kNative, { { "Who", "ObjectProperty", kParameter, words.t.anything } }, nullptr).object;
            const int32_t on_told = build.Add(witness, "OnTold", 0, kDefined, { { "Who", "ObjectProperty", kParameter, words.t.anything } }, [told](Code& c, const std::vector<Member>& v) { c.Variable(Op::FinalFunction, told).Variable(Op::LocalVariable, v[0].object).Do(Op::EndOfParameters).Do(Op::Return).Do(Op::Nothing); }).object;
            std::vector<Member> nothing;
            m.PutName(m.Data(build.AddClass("Witness", words.t.anything, nothing, { { "Told", told }, { "OnTold", on_told } }, 0, "None", witness).defaults), "None");
            cls("SeqAct_SetRadioTracklist", step, "whole: m_TracklistIndex"), cls("SeqAct_DetectableByWalkieTalkie", step, ""), cls("SeqAct_SetMapVisibility", step, "byte: Display"), cls("SeqCond_DoesObjectiveExist", step, "one: Objective");
            cls("SeqAct_SwapModel", step, "one: SkelMesh"), cls("SeqAct_ObjectCaster", step, "Times: m_LoopData flag: m_LoopValid"), cls("SeqAct_GetPawnType", step, "list-LinkGroup: Groups things: PawnTypes");
        });
    }
}

int main()
{
    std::string error;
    ScriptProgram program;
    for (const auto& [name, bytes] : { std::pair{ u"Engine", Engine() }, std::pair{ u"OurGameInput", Controls() }, std::pair{ u"OurGameOnlineSubsystem", Rewards() }, std::pair{ u"SHGame", Game() } })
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
        int made = 0;
        const auto make = [&](const std::u16string& kind) -> ScriptObject& { made++; return *world.Create(program.Find(kind), u"Thing" + std::u16string(1, char16_t(u'A' + made / 26)) + char16_t(u'a' + made % 26)); };
        const auto in = [&](ScriptObject& o, const char16_t* n) -> ScriptObject*& { return Field<ScriptObject*>(machine, o, n); };
        const auto yes = [&](ScriptObject& o, const char16_t* n) -> bool& { return Field<bool>(machine, o, n); };
        const auto real = [&](ScriptObject& o, const char16_t* n) -> float& { return Field<float>(machine, o, n); };
        const auto whole = [&](ScriptObject& o, const char16_t* n) -> int32_t& { return Field<int32_t>(machine, o, n); };
        const auto byte = [&](ScriptObject& o, const char16_t* n) -> uint8_t& { return Field<uint8_t>(machine, o, n); };
        const auto named = [&](ScriptObject& o, const char16_t* n) -> ScriptName& { return Field<ScriptName>(machine, o, n); };
        const auto list = [&](ScriptObject& o, const char16_t* n) -> ScriptArray& { return Field<ScriptArray>(machine, o, n); };
        const auto name = [&](const char16_t* text) { return machine.NameFrom(text); };
        const auto one_more = [&](ScriptObject& o, const char16_t* n) {
            ScriptArray& all = list(o, n);
            InsertInArray(ElementOf(machine, o, n), all, all.count, 1);
            return InList(machine, o, n, all, all.count - 1);
        };
        // A step about `whom`, with these ways out
        const auto step = [&](const std::u16string& kind, std::initializer_list<ScriptObject*> whom, std::initializer_list<const char16_t*> outputs) -> ScriptObject& {
            ScriptObject& op = make(kind);
            one_more(op, u"InputLinks"), one_more(op, u"InputLinks"), whole(op, u"PlayerIndex") = -1;
            for (ScriptObject* one : whom)
                Steps::Append(machine, op, u"Targets", one);
            for (const char16_t* one : outputs)
                one_more(op, u"OutputLinks").Get<std::u16string>(u"LinkDesc") = one;
            return op;
        };
        const auto press = [&](ScriptObject& op, std::initializer_list<int> which) {
            for (int32_t i = 0; i < 2; i++)
                Steps::Input(machine, op, i).Get<bool>(u"bHasImpulse") = std::ranges::find(which, i) != which.end();
        };
        // Which of its ways out it takes: a bit for each
        const auto run = [&](ScriptObject& op, uint32_t function) {
            for (int32_t i = 0; i < Steps::Outputs(machine, op); i++)
                Steps::Output(machine, op, i).Get<bool>(u"bHasImpulse") = false;
            if (!ActivateSmallStep(machine, state, op, function))
                return -1;
            int out = 0;
            for (int32_t i = 0; i < Steps::Outputs(machine, op); i++)
                out |= Steps::Output(machine, op, i).Get<bool>(u"bHasImpulse") << i;
            return out;
        };
        ScriptObject &info = make(u"Engine.WorldInfo"), &game = make(u"SHGame.SHGameInfo"), &table = make(u"Engine.Actor");
        state.levels.emplace_back().actors = { &info }, in(info, u"Game") = &game;

        {
            ScriptObject &radio = make(u"SHGame.Radio"), &other = make(u"SHGame.Radio"), &op = step(u"SHGame.SeqAct_SetRadioTracklist", { &radio, &table, nullptr, &other }, { u"Out" });
            const auto tracks = [&](int32_t now, int32_t wanted) { return whole(radio, u"CurrentTrackListIndex") = whole(other, u"CurrentTrackListIndex") = now, whole(op, u"m_TracklistIndex") = wanted, run(op, 0x82C12878) == 1 && whole(radio, u"CurrentTrackListIndex") == whole(other, u"CurrentTrackListIndex") ? whole(radio, u"CurrentTrackListIndex") : -100; };
            Expect(tracks(0, 1) == 1 && tracks(1, 0) == 0 && tracks(0, 7) == 1 && tracks(1, -3) == 0, "there are two lists of tracks");
            Expect(tracks(-3, -3) == -3 && tracks(7, 7) == 7, "one that is there already stays, whatever it is");
        }
        const auto person = [&](const char16_t* kind) -> std::pair<ScriptObject*, ScriptObject*> {
            ScriptObject &who = make(kind), &mind = make(u"Engine.Controller");
            whole(who, u"Health") = 100;
            return { &who, &(in(mind, u"Pawn") = &who, mind) };
        };
        const auto [monster, mind] = person(u"SHGame.SHPawn");
        const auto [driver, controller] = person(u"SHGame.Wheelman");
        ScriptObject& nobody = make(u"Engine.Controller");
        {
            ScriptObject& op = step(u"SHGame.SeqAct_DetectableByWalkieTalkie", { monster, &table, &nobody, nullptr, controller }, { u"Out" });
            const auto both = [&](std::initializer_list<int> how) { return press(op, how), run(op, 0x82C01490) == 1 ? yes(*monster, u"m_Detectable") + 2 * yes(*driver, u"m_Detectable") : -1; };
            Expect(both({ 0 }) == 3 && both({ 0 }) == 3 && both({ 1 }) == 0 && both({ 1 }) == 0, "the radio hears somebody, or does not");
            both({ 0 });
            Expect(both({ 0, 1 }) == 0 && both({}) == 3 && both({}) == 0, "both at once is no; neither changes it");
            both({ 0 }), whole(*monster, u"Health") = 0;
            Expect(both({}) == 1 && whole(*monster, u"Health") == 0, "somebody dead was not heard");
            both({ 0 }), whole(*monster, u"Health") = 1, Inside(machine, *driver, u"m_PawnState").Get<int32_t>(u"Low") = 1 << 11, Inside(machine, *monster, u"m_PawnState").Get<int32_t>(u"High") = 1 << 11;
            Expect(both({}) == 2 && !yes(*monster, u"m_Other"), "nor somebody in a silent state");
        }
        {
            ScriptObject &place = make(u"SHGame.EntityBase"), &mark = make(u"SHGame.SHMapComponent"), &op = step(u"SHGame.SeqAct_SetMapVisibility", { &place, &table }, { u"Fail", u"Success" });
            byte(op, u"Display") = 2;
            Expect(run(op, 0x82ACBEB0) == 1, "a place without a mark");
            in(place, u"m_MapComponent") = &mark;
            Expect(run(op, 0x82ACBEB0) == 2 && byte(mark, u"Visibility") == 2 && byte(mark, u"ZOrder") == 0, "a mark on the map");
            ScriptObject &other = step(u"SHGame.SeqAct_SetMapVisibility", { &table, &place }, { u"Fail", u"Success" }), &none = step(u"SHGame.SeqAct_SetMapVisibility", {}, { u"Fail", u"Success" });
            Expect(run(other, 0x82ACBEB0) == 1 && run(none, 0x82ACBEB0) == 1 && byte(mark, u"Visibility") == 2, "only the first counts");
        }
        {
            ScriptObject &wanted = make(u"SHGame.SHObjective"), &op = step(u"SHGame.SeqCond_DoesObjectiveExist", {}, { u"True", u"False" }), &shelf = make(u"SHGame.BookCase"), &diary = make(u"SHGame.DiaryBook"), &page = make(u"SHGame.Objectives");
            Expect(run(op, 0x82ACA9E0) == 2, "no objective, no diary");
            in(op, u"Objective") = &wanted, Inside(machine, wanted, u"Record").Get<ScriptName>(u"TitleId") = name(u"Escape");
            bool refused = false;
            try
            {
                run(op, 0x82ACA9E0);
            }
            catch (const ScriptError&)
            {
                refused = true;
            }
            Expect(refused, "an objective needs a diary");
            in(game, u"BookCase") = &shelf, Steps::Append(machine, shelf, u"Books", &diary), named(diary, u"Identifier") = name(u"Diary"), Steps::Append(machine, diary, u"Contents", &page), named(page, u"Identifier") = name(u"Objectives");
            Expect(run(op, 0x82ACA9E0) == 2, "an empty page");
            one_more(page, u"Records").Get<ScriptName>(u"TextID") = name(u"Escape"), one_more(page, u"Records").Get<ScriptName>(u"TitleId") = name(u"Hide");
            Expect(run(op, 0x82ACA9E0) == 2, "others");
            one_more(page, u"Records").Get<ScriptName>(u"TitleId") = name(u"Escape"), one_more(page, u"Records");
            Expect(run(op, 0x82ACA9E0) == 1, "this one");
        }
        {
            ScriptObject &op = step(u"OurGameOnlineSubsystem.SeqAct_OurAchievementUnlock", {}, {}), &service = make(u"OurGameOnlineSubsystem.OurAchievements"), &other = make(u"OurGameOnlineSubsystem.Other");
            for (int32_t i = 0; i < 60; i++)
                one_more(service, u"Achievements").Get<int32_t>(u"Id") = 48 - i;
            const auto at = [&](int32_t number) -> uint8_t& { return InList(machine, service, u"Achievements", list(service, u"Achievements"), 48 - number).Get<uint8_t>(u"State"); };
            const auto won = [&] {
                std::vector<int32_t> all;
                for (int32_t i = -11; i <= 48; i++)
                    if (at(i) == 1)
                        all.push_back(i), at(i) = 0;
                return all;
            };
            in(op, u"Achievement") = &make(u"SHGame.SHAchievement_EndingA");
            Expect(run(op, 0x82A51978) == 0 && won().empty(), "an achievement without the console's service");
            state.subsystems = { &other, nullptr, &service };
            bool right = true;
            for (const auto& [kind, number] : kRewards)
            {
                in(op, u"Achievement") = &make(u"SHGame.SHAchievement_" + std::u16string(kind, kind + std::string(kind).size()));
                right &= run(op, 0x82A51978) == 0 && won() == std::vector<int32_t>{ number };
            }
            Expect(right, "each has its number");
            in(op, u"Achievement") = &make(u"SHGame.SHAchievement"), run(op, 0x82A51978);
            Expect(won() == std::vector<int32_t>{ -1 }, "one of no kind");
            in(op, u"Achievement") = &make(u"SHGame.SHAchievement_EndingE"), at(13) = 2, run(op, 0x82A51978);
            Expect(at(13) == 2 && won().empty(), "one that the player has");
            in(op, u"Achievement") = nullptr;
            Expect(run(op, 0x82A51978) == 0 && won().empty(), "none");
            state.subsystems.clear();
        }
        {
            ScriptObject &player = make(u"OurGameInput.OurInputController"), &input = make(u"OurGameInput.OurPlayerInput"), &layers = make(u"OurGameInput.InputLayers"), &layer = make(u"OurGameInput.InputLayer_Game");
            in(player, u"PlayerInput") = &input, in(input, u"Layers") = &layers, in(layers, u"Outer") = &input, in(layer, u"Outer") = &layers, named(layer, u"Name") = name(u"Game"), Steps::Append(machine, layers, u"Layers", &layer), yes(layer, u"bEnabled") = true;
            ScriptObject& op = step(u"OurGameInput.SeqAct_ActivateInputLayer", { &player }, { u"Failed", u"Success" });
            named(op, u"LayerName") = name(u"Game"), press(op, { 1 });
            const ScriptArray& off = list(layer, u"Disablers");
            Expect(run(op, 0x82A46B38) == 2 && off.count == 1 && *reinterpret_cast<ScriptName*>(off.data) == name(u"SeqAct_ActivateInputLayer"), "a step switches a layer off");
            press(op, { 0 });
            Expect(run(op, 0x82A46B38) == 2 && off.count == 0, "and on");
            named(op, u"LayerName") = name(u"Other");
            Expect(run(op, 0x82A46B38) == 1, "one that is not there");
            ScriptObject& no_inputs = make(u"OurGameInput.SeqAct_ActivateInputLayer");
            Steps::Append(machine, no_inputs, u"Targets", &player), named(no_inputs, u"LayerName") = name(u"Game"), one_more(no_inputs, u"OutputLinks").Get<std::u16string>(u"LinkDesc") = u"Success";
            Expect(run(no_inputs, 0x82A46B38) == 1 && off.count == 1, "without a way in it switches off");
            ScriptObject &other = step(u"OurGameInput.SeqAct_ActivateInputLayer", { &table, &player }, { u"Failed", u"Success" }), &none = step(u"OurGameInput.SeqAct_ActivateInputLayer", {}, { u"Failed", u"Success" });
            named(other, u"LayerName") = named(none, u"LayerName") = name(u"Game"), press(other, { 0 }), press(none, { 0 });
            Expect(run(other, 0x82A46B38) == 1 && run(none, 0x82A46B38) == 1 && off.count == 1, "nobody who plays");
        }
        {
            ScriptObject &first = make(u"SHGame.ObjectCaster"), &second = make(u"SHGame.ObjectCaster"), &op = step(u"SHGame.SeqAct_ObjectCaster", { &first, &table, nullptr, &second }, {});
            using Times = std::array<float, 3>;
            yes(first, u"m_IsEnabled") = yes(op, u"m_LoopValid") = true, Field<Times>(machine, op, u"m_LoopData") = { 3, 4, 5 };
            const auto now = [&](std::initializer_list<int> how, float wait, bool loops) {
                for (ScriptObject* one : { &first, &second })
                    real(*one, u"m_TimeToCast") = wait, yes(*one, u"m_LoopInProgress") = loops, Field<Times>(machine, *one, u"m_LoopData") = {};
                return press(op, how), run(op, 0x82C12628);
            };
            const auto is = [&](ScriptObject& one, float wait, bool loops, const Times& times) { return real(one, u"m_TimeToCast") == wait && yes(one, u"m_LoopInProgress") == loops && Field<Times>(machine, one, u"m_LoopData") == times; };
            now({ 0 }, -1, true);
            Expect(is(first, 0, false, {}) && is(second, -1, true, {}), "it throws one now, if it is on");
            now({ 0, 1 }, 2, true);
            Expect(is(first, 2, true, {}), "not while it waits to throw one");
            now({ 0 }, 0, true);
            Expect(is(first, 0, true, {}), "nor when that is now");
            now({ 1 }, -1, false);
            Expect(is(first, 3, true, { 3, 4, 5 }) && is(second, -1, false, {}), "it throws again and again, if it is on");
            now({}, 2, true);
            Expect(is(first, -1, true, {}) && is(second, -1, true, {}), "it stops, on or not");
            yes(op, u"m_LoopValid") = false, now({}, 2, true);
            Expect(is(first, 2, true, {}), "a step with bad times does nothing");
        }
        {
            ScriptObject& op = step(u"SHGame.SeqAct_GetPawnType", { controller }, { u"current shgame.wheelman", u"Current Not Found", u"Previous SHGame.SHPawn", u"Previous Not Found", u"Current SHGame.SHPawn", u"Previous SHGame.Wheelman" });
            const auto group = [&](const char16_t* called, int32_t first, int32_t count) {
                const Members one = one_more(op, u"Groups");
                one.Get<std::u16string>(u"m_Name") = called, one.Get<int32_t>(u"m_OLinkFirst") = first, one.Get<int32_t>(u"m_OLinksNum") = count;
            };
            group(u"Current", 0, 2), group(u"Previous", 2, 4);
            const auto ask = [&] { return run(op, 0x82C019A8); };
            const auto kind = [&](const char16_t* path) { const auto id = program.Find(path); return world.Refer(id.package, id.object); };
            Expect(ask() == 0b1010, "no kinds are asked for");
            Steps::Append(machine, op, u"PawnTypes", nullptr), Steps::Append(machine, op, u"PawnTypes", kind(u"SHGame.SHPawn"));
            Expect(ask() == 0b1010, "another kind");
            Steps::Append(machine, op, u"PawnTypes", kind(u"SHGame.Wheelman"));
            Expect(ask() == 0b1001, "somebody of a kind");
            const auto before = [&](const char16_t* path) {
                ScriptArray& all = list(game, u"CurrentPawnClasses");
                InsertInArray(ElementOf(machine, game, u"CurrentPawnClasses"), all, all.count, 1);
                reinterpret_cast<std::u16string*>(all.data)[all.count - 1] = path;
            };
            before(u"SHGame.WHEELMAN"), before(u"SHGame.Radio");
            Expect(ask() == 0b1001, "who they are now is not who they were");
            before(u"SHGame.SHPAWN"), before(u"SHGame.Wheelman");
            Expect(ask() == 0b0101, "who they were");
            list(op, u"Targets").count = 0;
            Expect(ask() == 0b100010, "nobody");
            in(info, u"Game") = nullptr;
            Expect(ask() == 0b1010, "no game");
        }
        {
            std::vector<std::pair<ScriptObject*, ScriptObject*>> heard;
            machine.Register(u"SHGame.Witness.Told", [&](NativeCall& c) { heard.push_back({ c.self, c.Get<ScriptObject*>(0) }); });
            ScriptObject& witness = make(u"SHGame.Witness");
            const auto tells = [&](const char16_t* kind, uint32_t function) {
                ScriptObject& op = step(kind, { &witness }, {});
                yes(op, u"bCallHandler") = true, named(op, u"HandlerName") = name(u"OnTold"), heard.clear();
                return ActivateSmallStep(machine, state, op, function) && heard.size() == 1 && heard[0] == std::pair(&witness, &op);
            };
            Expect(tells(u"SHGame.SeqAct_SetRadioTracklist", 0x82C12878) && tells(u"SHGame.SeqAct_DetectableByWalkieTalkie", 0x82C01490) && tells(u"SHGame.SeqAct_SetMapVisibility", 0x82ACBEB0) && tells(u"SHGame.SeqAct_ObjectCaster", 0x82C12628) && tells(u"SHGame.SeqAct_SwapModel", 0x82C0FC50)
                    && tells(u"OurGameOnlineSubsystem.SeqAct_OurAchievementUnlock", 0x82A51978) && !tells(u"OurGameInput.SeqAct_ActivateInputLayer", 0x82A46B38) && !tells(u"SHGame.SeqAct_GetPawnType", 0x82C019A8),
                "some kinds tell what the script names, two do not");
        }
        Expect(!ActivateSmallStep(machine, state, table, 0x82C01E28) && !UpdateSmallStep(machine, state, table, 0x82C12628, 0.1f), "other steps");
    }
    catch (const std::exception& problem)
    {
        std::printf("FAIL: %s\n", problem.what());
        return 1;
    }
    std::printf(g_failures ? "%d failed\n" : "all passed\n", g_failures);
    return g_failures ? 1 : 0;
}
