// What the player finds: maps and mysteries for the diary (map_marks.h, diary.h), and things that break under blows (smashed_things.h). With made-up
// things and no game data. The comparison with the original is native/parity/script_test.cpp.

#include "animation_notes.h"
#include "diary.h"
#include "ai_orders.h"
#include "film_words.h"
#include "hands.h"
#include "reach.h"
#include "interface_films.h"
#include "map_marks.h"
#include "mind_world.h"
#include "smashed_things.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <exception>
#include <string>
#include <utility>
#include <vector>

namespace
{
    using namespace MindTest;
    using Text = std::u16string;
    using Number = EngineState::MapNumber;

    struct Test : MindWorld
    {
        ScriptObject *maps = nullptr, *page = nullptr;

        Test()
        {
            maps = In(*game, u"MapWorker") = &Make(u"SHGame.SHMapWorker");
            RegisterDiary(machine, state);
            page = &Make(u"SHGame.SHMap", u"MapPage"), Yes(*info, u"bBegunPlay") = true;
            machine.Register(u"GFxUI.GFxMoviePlayer.ApplyPriorityEffect", [](NativeCall&) {});
        }
        // A film that has areas of these names drawn on it
        ScriptObject& Film(const Text& path, std::initializer_list<const char*> names)
        {
            using namespace TestFilm;
            TestFilm::Bytes areas = ListOf({});
            TestFilm::Bytes steps = SetV("_boundProvider", areas);
            int32_t i = 0;
            for (const char* const name : names)
                steps = steps + SetM(V("_boundProvider"), std::to_string(i++).c_str(), ObjectOf({ { "name", K(name) } }));
            const std::vector<uint8_t> bytes = File(Runs(steps) + kShow);
            ScriptObject& file = Make(u"GFxUI.SwfMovie", path);
            ScriptArray& raw = List(file, u"RawData");
            InsertInArray(ElementOf(machine, file, u"RawData"), raw, 0, int32_t(bytes.size())), std::memcpy(raw.data, bytes.data(), bytes.size());
            return file;
        }
        Members Map(int32_t i) { return InList(machine, *maps, u"CollectedMaps", List(*maps, u"CollectedMaps"), i); }
        Members Areas() { return Inside(machine, *maps, u"Volumes"); }
        Members More(const Members& of, const char16_t* name)
        {
            ScriptArray& all = of.Get<ScriptArray>(name);
            InsertInArray(of.ElementOf(name), all, all.count, 1);
            return of.InList(name, all.count - 1);
        }
        using MindWorld::More;
        Members Area(int32_t number, ScriptObject* map, const char16_t* bounds)
        {
            const Members one = More(Areas(), u"Infos");
            one.Get<Number>(u"VolumeID") = { number, 0, 0, 1 }, one.Get<ScriptObject*>(u"Map") = map, one.Get<ScriptName>(u"MapBoundaries") = Name(bounds);
            one.Inside(u"Boundaries").Get<Vector>(u"Min") = { 0, 0, 0 }, one.Inside(u"Boundaries").Get<Vector>(u"Max") = { 100, 200, 10 };
            one.Get<float>(u"IconScale") = 50, one.Get<float>(u"DirectionOffset") = 90;
            return one;
        }
        std::vector<ScriptName> Names(const Members& of, const char16_t* name)
        {
            const ScriptArray& all = of.Get<ScriptArray>(name);
            const auto* const first = reinterpret_cast<const ScriptName*>(all.data);
            return { first, first + all.count };
        }
        bool Has(const Text& text, const char16_t* part) { return text.find(part) != Text::npos; }

        void Maps()
        {
            ScriptObject &town = Film(u"Maps.Town", { "Square", "", "Yard", "Square" }), &house = Film(u"Maps.House", { "Cellar" });
            ScriptObject &screen = *(In(*game, u"HUD") = &Make(u"SHGame.SHHudWorker")), &counts = *(In(*game, u"GameStats") = &Make(u"SHGame.GameStats"));
            In(*player, u"OnScreenTextManager") = &Make(u"SHGame.CloudManager");
            In(*game, u"WorldState") = &Make(u"SHGame.SHWorldState");
            Area(1, &town, u"Nowhere"), Area(2, nullptr, u"Yard"), Area(3, &house, u"Cellar");
            int opened = 0;
            machine.Register(u"SHGame.SHMapWorker.OpenDiary", [&](NativeCall& c) { opened += c.Get<ScriptObject*>(0) == player; });
            const auto hears = [&] { // whether the diary's part heard of a new one, and whether the screen shows it
                const bool sorts = std::exchange(Yes(*page, u"bNeedSortMaps"), false) && std::exchange(Yes(*page, u"bDirty"), false);
                const Members icons = Inside(machine, screen, u"PendingNotifyIcons");
                ScriptArray& all = icons.Get<ScriptArray>(u"Icons");
                const bool shown = all.count > 0;
                ResizeArray(icons.ElementOf(u"Icons"), all, 0);
                return std::pair{ sorts, shown };
            };
            constexpr std::pair kQuiet{ false, false }, kShown{ true, true }, kHeard{ true, false };
            Of<ScriptDelegate>(*maps, u"__OnNewMapCollected__Delegate") = { page, Name(u"OnNewMapCollected") };

            AddMap(machine, state, *maps, nullptr, true, true);
            Expect(!Count(*maps, u"CollectedMaps") && !opened, "no map is none");
            AddMap(machine, state, *maps, &town, true, false);
            Expect(Count(*maps, u"CollectedMaps") == 1 && Map(0).Get<Text>(u"PathName") == Folded(u"Maps.Town") && Map(0).Get<Text>(u"Resource") == u"gfx://Maps/Town" && Map(0).Get<int32_t>(u"UpMap") == -1 && Map(0).Get<int32_t>(u"DownMap") == -1,
                   "a new map is among those of the player");
            Expect(Names(Map(0), u"Boundaries") == std::vector{ Name(u"Square"), Name(u"Yard") }, "its film says what is drawn on it");
            const ScriptArray& on_it = Map(0).Get<ScriptArray>(u"Volumes");
            const auto known = [&](int32_t i) { return Areas().InList(u"Infos", i).Get<bool>(u"bIsExplored"); };
            Expect(on_it.count == 2 && reinterpret_cast<const Number*>(on_it.data)[0][0] == 1 && reinterpret_cast<const Number*>(on_it.data)[1][0] == 2 && known(0) && !known(1) && !known(2), "the areas on it are found, and its own are known");
            Expect(hears() == kShown && Yes(*maps, u"bForceUpdate") && !opened && Count(counts, u"Keys") == 1, "the diary hears of it, and it is counted");
            AddMap(machine, state, *maps, &town, true, true);
            Expect(Count(*maps, u"CollectedMaps") == 1 && hears() == kQuiet && opened == 1, "the same one again only opens the diary");

            // Out of the hand
            ScriptObject& found = Make(u"SHGame.SHInventory_Map");
            const Members what = Inside(machine, found, u"m_MapDef");
            ScriptArray& all = what.Get<ScriptArray>(u"m_Maps");
            ResizeArray(what.ElementOf(u"m_Maps"), all, 2), reinterpret_cast<ScriptObject**>(all.data)[0] = &house, reinterpret_cast<ScriptObject**>(all.data)[1] = &Film(u"Maps.Attic", {});
            what.Get<bool>(u"m_NotifyPlayer") = what.Get<bool>(u"m_OpenDiary") = true;
            GetFromMap(machine, state, found);
            Expect(Count(*maps, u"CollectedMaps") == 3 && hears() == kShown && opened == 2 && Names(Map(2), u"Boundaries").empty(), "one find may have several, and tells of the first");

            AddMap(machine, state, *maps, &Film(u"Maps.Roof", {}), false, false);
            const bool quietly = hears() == kHeard;
            ResizeArray(ElementOf(machine, *maps, u"CollectedMaps"), List(*maps, u"CollectedMaps"), 3);
            Expect(quietly, "another comes without a word");

            // In the order of the settings
            SettingsFiles settings;
            SettingsSection& order = settings.Make(SettingsFiles::FileFor(u"Game"), u"SHMap");
            order.Add(u"PriorityList", u"maps.attic"), order.Add(u"PriorityList", u"Maps.Missing"), order.Add(u"PriorityList", u"Maps.Town");
            const auto names = [&] {
                Text out;
                for (int32_t i = 0; i < Count(*maps, u"CollectedMaps"); i++)
                    out += Map(i).Get<Text>(u"Resource").substr(11) + u" ";
                return out;
            };
            SortMaps(machine, *maps);
            const Text before = names();
            world.UseSettings(&settings), SortMaps(machine, *maps);
            const Text after = names();
            Whole(*maps, u"FisrtTransientMapIndex") = 1, order.Add(u"PriorityList", u"Maps.House"), SortMaps(machine, *maps);
            Expect(before == u"Town House Attic " && after == u"Attic Town House " && names() == after, "the settings say which comes first");
            order.Set(u"PriorityList", u"Maps.House"), SortMaps(machine, *maps);
            Expect(names().substr(0, 6) == u"Attic ", "the first ones always stay");
            world.UseSettings(nullptr);

            // Where the player is
            const auto place = [&](const char16_t* name) {
                for (int32_t i = 0; i < Count(*maps, u"CollectedMaps"); i++)
                    if (Map(i).Get<Text>(u"Resource").substr(11) == name)
                        return i;
                return -1;
            };
            const auto stands = [&](int32_t n) { Areas().Get<Number>(u"ActiveVolumeID") = { n, 0, 0, n ? 1 : 0 }; return MapAroundPlayer(machine, *maps); };
            Expect(stands(1) == place(u"Town") && stands(3) == place(u"House") && stands(2) == 0 && stands(0) == 0, "the map of where the player is, or else the first");

            // What a page says to its film
            const Members marks = Inside(machine, *maps, u"Components");
            ScriptObject& sign = Make(u"Engine.Texture2D", u"Icons.Sign");
            for (int32_t i = 0; i < 4; i++)
            {
                const Members mark = More(marks, u"Infos");
                mark.Get<Number>(u"ComponentID") = { 0x10 + i, 0, 0, 0 }, mark.Get<Vector>(u"Location") = { 25, 50, 0 }, mark.Get<ScriptObject*>(u"Resource") = i == 3 ? nullptr : &sign;
                mark.Get<uint8_t>(u"ZOrder") = uint8_t(i), mark.Get<float>(u"Rotation") = 10;
                mark.Inside(u"Scale").Get<float>(u"X") = 2, mark.Inside(u"Scale").Get<float>(u"Y") = 4;
                state.map_contents[{ 1, 0, 0, 1 }].push_back({ { 0x10 + i, 0, 0, 0 }, i != 1 });
            }
            stands(1);
            const auto texts = [&](const char16_t* name) { return TextsOfMap(machine, state, *page, *maps, place(name)); };
            std::vector<Text> said = texts(u"Town");
            Expect(said.size() == 3 && said[0] == u"source=gfx://Maps/Town|bounds=nowhere|", "a page says which map it is and where the player is, and then the marks that are shown");
            Expect(Has(said[1], u"name=Sign_00000012000000000000000000000000|") && Has(said[2], u"name=Sign_00000010000000000000000000000000|") && Has(said[1], u"|zorder=2|") && Has(said[1], u"|image=img://Icons/Sign|"), "the highest first");
            Expect(Has(said[1], u"|x=0.250000|y=0.250000|") && Has(said[1], u"|rotation=100.000000|xscale=1.000000|yscale=2.000000|alpha=100.000000|color=16777215|"), "where it is, how it lies and how large it is");
            Areas().InList(u"Infos", 0).Get<float>(u"DirectionOffset") = 0;
            Expect(Has(texts(u"Town")[1], u"|x=0.250000|y=0.750000|"), "an area that isn't turned has its sides the other way round");
            Areas().InList(u"Infos", 0).Get<ScriptName>(u"MapBoundaries") = {};
            Expect(texts(u"Town")[0] == u"source=gfx://Maps/Town|bounds=default|" && texts(u"House")[0] == u"source=gfx://Maps/House|bounds=default|", "without a name it is the usual one");
            Inside(machine, *In(*game, u"WorldState"), u"WorldType").Get<uint8_t>(u"Current") = 1;
            Expect(texts(u"Town").size() == 1, "the other world has no marks");
            Expect(Count(*page, u"Cache") == 2 && At(*page, u"Cache", 0) == &town, "the films are kept");
            for (const char16_t* const more : { u"Maps.M1", u"Maps.M2", u"Maps.M3", u"Maps.M4" })
                AddMap(machine, state, *maps, &Film(more, {}), false, false), texts(more + 5);
            Expect(Count(*page, u"Cache") == 5 && At(*page, u"Cache", 0) == &house, "but only five of them");
            Map(0).Get<Text>(u"Resource").clear();
            Expect(TextsOfMap(machine, state, *page, *maps, 0).empty(), "a map without a film has nothing to say");

            // A film that isn't there yet
            Text asked;
            state.load_package_now = [&](const Text& package) { asked += package + u" ", Make(u"GFxUI.SwfMovie", package.substr(0, 3) + u".Film"); };
            Expect(!FilmByName(machine, state, u"Nowhere") && asked.empty() && FilmByName(machine, state, u"New.Film") && asked == u"New ", "a film comes with its package");
            state.has_package = [](const Text& package) { return package == u"Old_SF"; };
            Expect(FilmByName(machine, state, u"Old.Film") && asked == u"New Old_SF " && !FilmByName(machine, state, u"Not.Film") && asked == u"New Old_SF ", "by the name that it has on the disc");
            In(*game, u"MapWorker") = nullptr, GetFromMap(machine, state, found);
            Expect(Count(screen, u"PendingInfos") == 0, "nobody keeps maps");
        }

        void Finding()
        {
            ScriptObject &screen = *(In(*game, u"HUD") = &Make(u"SHGame.SHHudWorker")), &shelf = *(In(*game, u"BookCase") = &Make(u"SHGame.BookCase")), &diary = Make(u"SHGame.DiaryBook"), &mysteries = Make(u"SHGame.Mysteries");
            In(*game, u"GameStats") = &Make(u"SHGame.GameStats"), In(*game, u"WorldState") = &Make(u"SHGame.SHWorldState");
            Of<ScriptName>(diary, u"Identifier") = Name(u"Diary"), Of<ScriptName>(mysteries, u"Identifier") = Name(u"Mysteries"), Put(shelf, u"Books", { &diary }), Put(diary, u"Contents", { &mysteries });
            In(*hands, u"m_InvManager") = bag, More(*hands, u"m_AttachPoints");
            ScriptObject &action = Make(u"SHGame.PawnActionPickUp"), &tale = Make(u"GFxUI.SwfMovie", u"Tales.Lost"), &icon = Make(u"Engine.Texture2D", u"Icons.New"), &picture = Make(u"Engine.Texture2D", u"Icons.Kit");
            int opened = 0;
            machine.Register(u"SHGame.BookContentBase.OpenDiary", [&](NativeCall&) { opened++; });
            const auto thing = [&](const char16_t* kind) -> ScriptObject& {
                ScriptObject &one = Make(kind), &what = *(In(one, u"m_Definition") = &Make(u"SHGame.SHInventoryDef"));
                In(one, u"m_Mesh") = &Make(u"Engine.StaticMeshComponent"), In(one, u"m_PickedUpNotifyIcon") = &icon, Whole(one, u"m_Amount") = 1, Inside(machine, what, u"m_Data").Get<Text>(u"m_ID") = kind;
                return one;
            };
            const auto keep = [&](ScriptObject& one) { In(action, u"m_Item") = &one, KeepFound(machine, state, *hands, action); };
            const auto icons = [&] { return Inside(machine, screen, u"PendingNotifyIcons").Get<ScriptArray>(u"Icons").count; };
            const auto shown = [&] { return Inside(machine, screen, u"PendingItems"); };

            ScriptObject& page_of_it = thing(u"SHGame.SHInventory_Mystery");
            const Members what = Inside(machine, page_of_it, u"m_MysteryDef");
            what.Get<ScriptObject*>(u"m_GfxMovie") = &tale, what.Get<bool>(u"m_OpenDiary") = true;
            keep(page_of_it);
            Expect(Count(mysteries, u"Records") == 1 && InList(machine, mysteries, u"Records", List(mysteries, u"Records"), 0).Get<ScriptObject*>(u"Renderer") == &tale && opened == 1, "a mystery goes into the diary");
            Expect(!Count(*bag, u"m_Slots") && (Whole(page_of_it, u"m_Flags") & 8), "and not into the bag");
            ScriptObject &map = thing(u"SHGame.SHInventory_Map"), &yard = Film(u"Maps.Yard", { "Yard" });
            const Members its = Inside(machine, map, u"m_MapDef");
            ResizeArray(its.ElementOf(u"m_Maps"), its.Get<ScriptArray>(u"m_Maps"), 1), *reinterpret_cast<ScriptObject**>(its.Get<ScriptArray>(u"m_Maps").data) = &yard;
            In(*player, u"OnScreenTextManager") = &Make(u"SHGame.CloudManager");
            keep(map);
            Expect(Count(*maps, u"CollectedMaps") == 1 && !Count(*bag, u"m_Slots") && !icons(), "so does a map");
            In(*game, u"MapWorker") = nullptr, machine.ClearWarnings(), keep(map);
            Expect(!machine.Warnings().empty(), "if there is somebody who keeps them");

            ScriptObject& kit = thing(u"SHGame.SHInventory_Medikit");
            keep(kit);
            const bool quiet = !icons() && !shown().Get<ScriptArray>(u"Data").count;
            const Members words = Inside(machine, *In(kit, u"m_Definition"), u"m_Desc");
            words.Get<ScriptObject*>(u"m_Picture") = &picture, words.Get<ScriptName>(u"m_BDesc") = Name(u"Kit.Name");
            keep(kit);
            Expect(quiet && icons() == 1 && shown().Get<ScriptArray>(u"Data").count == 1 && Yes(screen, u"bIsDirty"), "a thing with a picture is shown");
            const Members one = shown().InList(u"Data", 0);
            Expect(one.Get<Text>(u"Image") == u"img://Icons/Kit" && !one.Get<Text>(u"Text").empty() && one.Get<float>(u"Duration") == 3.0f, "for three seconds");
            Expect(Count(*bag, u"m_Slots") == 1, "and lies in the bag");
        }

        // The key has been held long enough: what was chosen is used
        void Using()
        {
            ScriptObject &reach = Make(u"SHGame.SHInteractionManager"), &rule = Make(u"OurGameInput.InputRule"), &lever = Make(u"Engine.Actor");
            const auto choose = [&](std::initializer_list<ScriptObject*> ways) {
                const Members chosen = Inside(machine, reach, u"m_Selected");
                ResizeArray(chosen.ElementOf(u"m_Interactions"), chosen.Get<ScriptArray>(u"m_Interactions"), int32_t(ways.size()));
                std::copy(ways.begin(), ways.end(), reinterpret_cast<ScriptObject**>(chosen.Get<ScriptArray>(u"m_Interactions").data));
            };
            ScriptObject &pull = Make(u"SHGame.SHInteraction"), &push = Make(u"SHGame.SHInteraction");
            In(pull, u"m_Target") = &lever, Byte(pull, u"m_ID") = 3;
            const int32_t before = Count(*input, u"m_InputRequests");
            Of<ScriptName>(Default(u"SHGame.SHAIServiceRequestInputInteract"), u"m_ServiceID") = Name(u"Input");
            const auto asked = [&] { return Count(*input, u"m_InputRequests") - before; };
            choose({ &pull, &push });
            UseChosen(machine, state, reach, rule), Byte(rule, u"State") = 1, UseChosen(machine, state, reach, rule);
            Expect(!asked(), "not before the key has done its work");
            Byte(rule, u"Result") = 3;
            Expect(Refused([&] { UseChosen(machine, state, reach, rule); }, "nobody"), "somebody has to do it");
            In(reach, u"m_Pawn") = murphy, UseChosen(machine, state, reach, rule);
            Expect(asked() == 1, "then the player is asked to do it");
            ScriptObject& request = *At(*input, u"m_InputRequests", before);
            ScriptObject* const agent = In(request, u"m_InteractionAgent");
            Expect(IsA(&request, u"SHGame.SHAIServiceRequestInputInteract") && agent && In(*agent, u"m_WrappedObject") == &lever && Byte(*agent, u"m_InteractionId") == 3, "the first of the ways, with its thing");
            choose({}), UseChosen(machine, state, reach, rule);
            Expect(asked() == 1, "nothing chosen, nothing to do");
        }

        // Steps that ask the player for keys, and a few others that give orders
        void Orders()
        {
            ScriptObject& partner = Person(u"SHGame.SHPawn", { 5, 0, 0 });
            ScriptObject &his = Agent(&partner), &rule = Make(u"OurGameInput.InputRule");
            const auto step = [&](const char16_t* kind) -> ScriptObject& {
                ScriptObject& op = Make((std::u16string(u"SHGameAI.ScriptControl_") + kind).c_str());
                More(op, u"InputLinks").Get<bool>(u"bHasImpulse") = true, Put(op, u"Targets", { murphy });
                More(op, u"OutputLinks").Get<std::u16string>(u"LinkDesc") = u"Completed", More(op, u"OutputLinks").Get<std::u16string>(u"LinkDesc") = u"Failed";
                Agent(&op, u"SHGameAI.AIAgent");
                return op;
            };
            const auto asked = [&](ScriptObject& op) -> ScriptObject& { // the request that it has made
                StartOrders(machine, state, op);
                return *At(op, u"m_Requests", Count(op, u"m_Requests") - 1);
            };
            const auto remembers = [&](ScriptObject& request) { return IsA(&request, u"SHGameAI.SHAIServiceRequestMemoryInsert") ? machine.World().Names().Text(Of<ScriptName>(request, u"m_IndexToInsert")) : std::u16string(); };
            const auto nothing = [&](ScriptObject& request) { return IsA(&request, u"SHGameAI.AIServiceRequestScriptControlCommand") && Byte(request, u"m_Status") == 2; };

            ScriptObject &force = step(u"ScriptedInputForce"), &pattern = Make(u"SHGameAI.SHAIScriptedInputForceData");
            Expect(Refused([&] { StartOrders(machine, state, force); }, "without what is to happen"), "scripted input needs to be told what");
            In(force, u"m_Data") = &pattern, Real(pattern, u"m_MaximalSpeed") = 4;
            Expect(nothing(asked(force)), "pressing nothing is not possible");
            In(pattern, u"m_SequenceRule") = &rule;
            More(force, u"VariableLinks").Get<std::u16string>(u"LinkDesc") = u"Other Animation Target";
            ScriptObject& whom = Make(u"Engine.SeqVar_Object");
            In(whom, u"ObjValue") = &partner;
            const Members link = InList(machine, force, u"VariableLinks", List(force, u"VariableLinks"), 0);
            const DefinitionId of_link = program.Find(u"Engine.SeqVar_Object");
            link.Get<ScriptObject*>(u"ExpectedType") = machine.World().Refer(of_link.package, of_link.object);
            ResizeArray(link.ElementOf(u"LinkedVariables"), link.Get<ScriptArray>(u"LinkedVariables"), 1), *reinterpret_cast<ScriptObject**>(link.Get<ScriptArray>(u"LinkedVariables").data) = &whom;
            ScriptObject& request = asked(force);
            ScriptObject* const data = In(request, u"m_ObjectToInsert");
            Expect(remembers(request) == u"AI_ScriptedInput" && data && data != &pattern && Real(*data, u"m_MaximalSpeed") == 4 && In(*data, u"m_SequenceRule") == &rule, "the player gets a copy of what is set");
            Expect(In(*In(*data, u"m_Instigator"), u"m_WrappedObject") == &force && Count(*data, u"m_OtherActors") == 1 && At(*data, u"m_OtherActors", 0) == &his, "with the step and the others that take part");
            Expect(!FollowInput(machine, force) && Count(force, u"m_Requests") == 1, "the step waits");
            Byte(request, u"m_Status") = 1;
            Expect(!FollowInput(machine, force) && !Count(force, u"m_Requests"), "also when the request has been heard");
            Byte(force, u"m_Status") = 3;
            Expect(FollowInput(machine, force), "until somebody tells it how it ended");

            ScriptObject& contest = asked(step(u"ScriptedInputContest"));
            Expect(remembers(contest) == u"AI_ScriptedInput" && IsA(In(contest, u"m_ObjectToInsert"), u"SHGameAI.SHAIBehaviourPlayerContest"), "a contest");
            Expect(remembers(asked(step(u"ScriptedInputFinish"))) == u"AI_ScriptedInput", "the end of it needs nothing more");

            ScriptObject &search = step(u"ScriptedInputSearchingInRadius"), &round = *(In(search, u"m_Data") = &Make(u"SHGameAI.SHAIScriptedInputSearchingInRadiusData"));
            In(round, u"m_SequenceRule") = &rule;
            for (const float at : { 0.1f, 0.5f, 0.5f })
                More(round, u"m_ForceFeedback").Get<float>(u"m_Progress") = at;
            const bool wrong = nothing(asked(search));
            InList(machine, round, u"m_ForceFeedback", List(round, u"m_ForceFeedback"), 2).Get<float>(u"m_Progress") = 0.6f;
            Expect(wrong && remembers(asked(search)) == u"AI_ScriptedInput", "the shaking has to grow");

            ScriptObject &row = step(u"ScriptedInputSequence"), &keys = *(In(row, u"m_Data") = &Make(u"SHGameAI.SHAIScriptedInputSequenceData"));
            Put(keys, u"m_SequenceRules", { nullptr });
            const bool empty = nothing(asked(row)) && !Count(keys, u"m_SequenceRules");
            Put(keys, u"m_SequenceRules", { nullptr, &rule, nullptr });
            Expect(empty && Count(*In(asked(row), u"m_ObjectToInsert"), u"m_SequenceRules") == 1, "empty places in a row of keys do not count");

            ScriptObject& old = step(u"ScriptedInput");
            const bool none = nothing(asked(old));
            const Members key = More(old, u"m_KeyAndAnimations");
            key.Get<ScriptName>(u"m_Key") = Name(u"Use"), key.Get<float>(u"m_AnimationBlendTime") = 0.5f;
            Inside(machine, old, u"m_AnimationFail").Get<ScriptName>(u"m_Animation") = Name(u"Falls"), Inside(machine, old, u"m_AnimationFail").Get<float>(u"m_AnimationEndDelta") = 0.25f;
            ScriptObject& plain = asked(old);
            const auto pair = [&](int32_t i) { return InList(machine, plain, u"m_KeyAndAnimations", List(plain, u"m_KeyAndAnimations"), i); };
            Expect(none && IsA(&plain, u"SHGameAI.SHAIServiceRequestScriptedInput") && In(plain, u"m_Activator") == &old && Count(plain, u"m_KeyAndAnimations") == 3, "the older kind has its keys and the two ends");
            Expect(pair(0).Get<ScriptName>(u"m_Key") == Name(u"Use") && pair(0).Get<float>(u"m_AnimationBlendTime") == 0.5f && pair(1).Get<ScriptName>(u"m_Key") == Name(u"SequencePressedInACorrectWay") &&
                       pair(2).Get<ScriptName>(u"m_Key") == Name(u"SequencePressedInABadWay") && pair(2).Get<ScriptName>(u"m_Animation") == Name(u"Falls") && pair(2).Get<float>(u"m_AnimationEndDelta") == 0.25f,
                   "with their animations");

            ScriptObject& stage = step(u"SetWheelmanState");
            Byte(stage, u"m_StateType") = 4;
            ScriptObject& number = asked(stage);
            const bool staged = remembers(number) == u"Stage" && Real(*In(number, u"m_ObjectToInsert"), u"m_Value") == 11;
            Byte(stage, u"m_StateType") = 8;
            const bool struck = remembers(asked(stage)) == u"ReqAttackLightning";
            Byte(stage, u"m_StateType") = 9;
            Expect(staged && struck && nothing(asked(stage)), "the Wheelman's stages");
            for (const auto& [kind, off, on, name] : { std::tuple{ u"SetPrisonerAbilities", u"m_KickContestProhibited", u"m_ChargeProhibited", u"ChargeProhibited" },
                                                       std::tuple{ u"SetShadowDollAbilities", u"m_TeleportShadowWhenTeleportedProhibited", u"m_ShadowSpawningProhibited", u"ShadowSpawningProhibited" } })
            {
                ScriptObject& op = step(kind);
                for (const char16_t* one : { u"m_ChargeProhibited", u"m_KickContestProhibited", u"m_EarSlapContestProhibited", u"m_StrongestAttacksProhibited" })
                    if (std::u16string_view(kind) == u"SetPrisonerAbilities")
                        Byte(op, one) = 2;
                Byte(op, off) = 2, Byte(op, on) = 1;
                ScriptObject& all = *Inside(machine, asked(op), u"m_ScriptCommand").Get<ScriptObject*>(u"m_AICommand");
                ScriptObject& first = *InList(machine, all, u"m_InputCommands", List(all, u"m_InputCommands"), 0).Inside(u"m_Command").Get<ScriptObject*>(u"m_AICommand");
                Expect(Count(all, u"m_InputCommands") == 1 && remembers(*In(first, u"m_ServiceRequest")) == name, "what a monster may not do");
            }
        }

        ScriptObject& Event(ScriptObject& of)
        {
            ScriptObject& event = Make(u"SHGame.SeqEvent_SmashableActor");
            Yes(*(In(event, u"ParentSequence") = &Make(u"Engine.Sequence")), u"bEnabled") = Yes(event, u"bEnabled") = true;
            for (int32_t i = 0; i < 2; i++)
                More(event, u"OutputLinks");
            Steps::Append(machine, of, u"GeneratedEvents", &event);
            return event;
        }

        void Breaking()
        {
            constexpr uint8_t kBroken = 2;
            ScriptObject &crate = Make(u"SHGame.SmashableActor"), &skin = Make(u"Engine.SkeletalMeshComponent"), &pieces = Make(u"Engine.SkeletalMeshComponent"), &plays = Make(u"Engine.AnimNodeSequence"), &speaker = Make(u"Engine.AudioComponent");
            ScriptObject &hit = Make(u"Engine.SoundCue"), &own_hit = Make(u"Engine.SoundCue"), &bursts = Make(u"Engine.SoundCue"), &splinters = Make(u"Engine.ParticleSystemComponent"), &event = Event(crate);
            const auto out = [&](int32_t i) { return Yes(event, u"bActive") = false, std::exchange(InList(machine, event, u"OutputLinks", List(event, u"OutputLinks"), i).Get<bool>(u"bHasImpulse"), false); };
            In(crate, u"SkeletalMeshComponent") = In(crate, u"CollisionComponent") = &skin, In(crate, u"SkeletalMeshComponentDestroyed") = &pieces, In(skin, u"Animations") = &plays, In(plays, u"SkelComponent") = &skin, In(crate, u"AudioComponent") = &speaker;
            Whole(crate, u"SmashStepsCount") = 2, Way(crate, u"Location") = { 1, 2, 3 };
            const auto step = [&](int32_t i) { return InList(machine, crate, u"SmashSteps", List(crate, u"SmashSteps"), i); };
            for (const float strength : { 50.0f, 20.0f })
                More(crate, u"SmashSteps").Get<float>(u"Hitpoints") = strength;
            ResizeArray(ElementOf(machine, crate, u"AnimNotifies"), List(crate, u"AnimNotifies"), 2);
            reinterpret_cast<float*>(List(crate, u"AnimNotifies").data)[0] = 1.0f, reinterpret_cast<float*>(List(crate, u"AnimNotifies").data)[1] = 2.0f;
            const Members usual = Inside(machine, crate, u"DefaultEffect");
            usual.Get<ScriptObject*>(u"SoundHit") = &hit, usual.Get<ScriptObject*>(u"SoundDestroy") = &bursts, step(1).Inside(u"Effect").Get<ScriptObject*>(u"SoundHit") = &own_hit;
            usual.Get<ScriptObject*>(u"ParticleDestroy") = &splinters;

            Smash(machine, state, crate, 30, nullptr);
            Expect(step(0).Get<float>(u"Hitpoints") == 20 && In(speaker, u"SoundCue") == &hit && Way(speaker, u"Location") == Vector{ 1, 2, 3 } && out(0) && !out(1) && !Yes(plays, u"bPlaying"), "a blow is heard, and the thing holds");
            Smash(machine, state, crate, 20, nullptr);
            Expect(step(0).Get<float>(u"Hitpoints") == 0 && In(speaker, u"SoundCue") == &bursts && !out(0) && !out(1) && Yes(plays, u"bPlaying") && !Whole(crate, u"CurrentSmashStep"), "the next one breaks a part off");

            // The note at the end of the part
            Real(plays, u"CurrentTime") = 1.0f;
            HearNoteOfSmashed(machine, state, crate, plays);
            Expect(Whole(crate, u"CurrentSmashStep") == 1 && Real(crate, u"AnimStartTime") == 1.1f && !Yes(plays, u"bPlaying") && out(0) && !out(1) && Byte(crate, u"State") != kBroken, "the animation ends there, and its level hears of it");
            Real(plays, u"CurrentTime") = 1.0f, HearNoteOfSmashed(machine, state, crate, plays);
            Expect(Whole(crate, u"CurrentSmashStep") == 1 && !out(0), "the same note counts once");

            // Only some weapons harm it
            ScriptObject &axe = Make(u"SHGame.SHInventory_Weapon"), &kind = Make(u"SHGame.SHInventoryDef");
            In(axe, u"m_Definition") = &kind, Inside(machine, kind, u"m_Data").Get<Text>(u"m_ID") = u"Axe_Fire";
            machine.ClearWarnings(), Smash(machine, state, crate, 5, player);
            const bool empty = !machine.Warnings().empty() && step(1).Get<float>(u"Hitpoints") == 20;
            More(*hands, u"m_AttachPoints").Get<ScriptObject*>(u"m_Weapon") = &axe;
            Smash(machine, state, crate, 5, player);
            const bool no_kind = step(1).Get<float>(u"Hitpoints") == 20;
            const auto allow = [&](const char16_t* text) {
                ScriptArray& kinds = List(crate, u"WeaponsCausingDamage");
                InsertInArray(ElementOf(machine, crate, u"WeaponsCausingDamage"), kinds, kinds.count, 1), reinterpret_cast<Text*>(kinds.data)[kinds.count - 1] = text;
            };
            allow(u""), allow(u"Hammer"), Smash(machine, state, crate, 5, player);
            Expect(empty && no_kind && step(1).Get<float>(u"Hitpoints") == 20 && !out(0), "bare hands and other weapons do nothing");
            allow(u"AXE"), Smash(machine, state, crate, 5, player);
            Expect(step(1).Get<float>(u"Hitpoints") == 15 && In(crate, u"AttackerInstigator") == player && In(speaker, u"SoundCue") == &own_hit && out(0), "all of one kind do, and a part may sound in its own way");
            ScriptObject &ghost = Make(u"SHGame.SHAIController"), &thing = Make(u"Engine.Pawn");
            In(ghost, u"Pawn") = &thing, machine.ClearWarnings(), Smash(machine, state, crate, 50, &ghost);
            Expect(step(1).Get<float>(u"Hitpoints") == 15 && !machine.Warnings().empty(), "what is no person can't");

            // To the end
            Smash(machine, state, crate, 50, player), Real(plays, u"CurrentTime") = 2.0f;
            HearNoteOfSmashed(machine, state, crate, plays);
            Expect(Whole(crate, u"CurrentSmashStep") == 2 && Byte(crate, u"State") == kBroken && !out(0) && out(1) && !In(crate, u"CollisionComponent"), "the last part leaves only pieces");
            Smash(machine, state, crate, 50, nullptr);
            Expect(!out(0) && !out(1), "which nobody can break further");
            In(skin, u"Animations") = nullptr, HearNoteOfSmashed(machine, state, crate, plays);
            Expect(Whole(crate, u"CurrentSmashStep") == 2, "without an animation there is nothing to hear");
            In(skin, u"Animations") = &plays, Real(plays, u"CurrentTime") = 9;
            Expect(Refused([&] { HearNoteOfSmashed(machine, state, crate, plays); }, "more steps than its animation"), "nor more than it has");
            Whole(crate, u"SmashStepsCount") = 3;
            Expect(Refused([&] { Smash(machine, state, crate, 1, nullptr); }, "more steps than it has"), "parts that there are not");

            // A saved game brings it back as far as it was
            ScriptObject &old = Make(u"SHGame.SmashableActor"), &its = Make(u"Engine.SkeletalMeshComponent"), &node = Make(u"Engine.AnimNodeSequence"), &left = Make(u"Engine.SkeletalMeshComponent"), &saved = Make(u"SHGame.SmashableActorSaveData");
            In(old, u"SkeletalMeshComponent") = In(old, u"CollisionComponent") = &its, In(old, u"SkeletalMeshComponentDestroyed") = &left, In(node, u"SkelComponent") = &its, Whole(old, u"SmashStepsCount") = 2;
            Real(saved, u"AnimStartTime") = 1.1f, Whole(saved, u"CurrentSmashStep") = 1, In(old, u"SaveDataTmp") = &saved;
            TickSmashable(machine, state, old);
            Expect(In(old, u"SaveDataTmp") == &saved && !Whole(old, u"CurrentSmashStep"), "it waits for its animations"), In(its, u"Animations") = &node;
            TickSmashable(machine, state, old);
            Expect(!In(old, u"SaveDataTmp") && Whole(old, u"CurrentSmashStep") == 1 && Real(old, u"AnimStartTime") == 1.1f && Yes(node, u"bPlaying") && std::abs(Real(node, u"CurrentTime") - 1.09f) < 1e-5f && Yes(its, u"bNeedsUpdateTransform"),
                   "then a saved game has it half broken, and plays the last moment again");
            Whole(saved, u"CurrentSmashStep") = 2, Whole(saved, u"State") = kBroken, In(old, u"SaveDataTmp") = &saved, In(left, u"SkeletalMesh") = &Make(u"Engine.SkeletalMesh"); state.skeletons[In(left, u"SkeletalMesh")], state.playing = true;
            TickSmashable(machine, state, old);
            Expect(Byte(old, u"State") == kBroken && !In(old, u"CollisionComponent") && Yes(old, u"bCollideActors"), "or in pieces");
            In(old, u"SaveDataTmp") = &saved, In(old, u"SkeletalMeshComponent") = nullptr;
            Expect(Refused([&] { TickSmashable(machine, state, old); }, "without a mesh"), "a thing with no mesh at all is a mistake");
        }
    };
}

int main()
{
    for (const char* const one : { "OnClose", "OnCleanup", "ConditionalClearPause", "PostWidgetInit" })
        more_tasks.push_back({ "GFxMoviePlayer", one, "", false, false });
    more_tasks.push_back({ "GFxMoviePlayer", "ApplyPriorityEffect", "flag: Blurs Hides" });
    for (const char* const one : { "OnFocusLost", "OnFocusGained" })
        more_tasks.push_back({ "GFxMoviePlayer", one, "whole: Player", false, false });
    more_tasks.push_back({ "SHMapWorker", "OpenDiary", "one: Who" }), more_tasks.push_back({ "BookContentBase", "OpenDiary", "one: Who" }), more_tasks.push_back({ "SHMap", "OnNewMapCollected", "SHMapInfo!: Map flag: Notify" });
    int failures = 0;
    for (void (Test::*const part)() : { &Test::Maps, &Test::Finding, &Test::Using, &Test::Orders, &Test::Breaking })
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
