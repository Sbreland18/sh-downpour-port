// Bringing the player's map up to date. On small packages made here (no game data). The comparison with the original is
// native/parity/script_test.cpp.

#include "level_steps.h"
#include "map_marks.h"
#include "sequences.h"
#include "test_types.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <string>

namespace
{
    using namespace Native;
    using namespace TestPackage;
    using Number = EngineState::MapNumber;

    int g_failures = 0;
    void Expect(bool ok, const char* what)
    {
        std::printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
        if (!ok)
            g_failures++;
    }
    Member Of(const char* name, int32_t kind) { return { name, "StructProperty", 0, kind }; }

    std::vector<uint8_t> Engine()
    {
        Maker m;
        Builder build{ m };
        const int32_t root = m.Add("Class", "Object", 0);
        Types t{ m, build, root };
        const int32_t place = t.Structure("Vector", { Real("X"), Real("Y"), Real("Z") }), turns = t.Structure("Rotator", { Whole("Pitch"), Whole("Yaw"), Whole("Roll") });
        const int32_t plane = t.Structure("Plane", { Real("X"), Real("Y"), Real("Z"), Real("W") }), matrix = t.Structure("Matrix", { Of("XPlane", plane), Of("YPlane", plane), Of("ZPlane", plane), Of("WPlane", plane) });
        t.Class("Object", 0, { One("Outer", root), Named("Name"), One("Class", root), One("ObjectArchetype", root), Of("ObjectFlags", t.Structure("QWord", { Whole("A"), Whole("B") })) }, root);
        const int32_t actor = t.Class("Actor", root, { One("Owner", root), Of("Location", place), Of("Rotation", turns), Flag("bHidden"), Flag("bDeleteMe") });
        t.Class("WorldInfo", actor, { One("Game", root), One("ControllerList", root) });
        t.Class("Pawn", actor, { Whole("Health") }), t.Class("PlayerController", t.Class("Controller", actor, { One("Pawn", root), One("NextController", root) }), {});
        t.Class("ActorComponent", root, { One("Owner", root), Flag("bAttached") });
        const int32_t hull = t.Structure("KConvexElem", { t.List("VertexData", "StructProperty", place), t.List("FaceTriData", "IntProperty") });
        t.Class("BrushComponent", root, { Of("Bounds", t.Structure("BoxSphereBounds", { Of("Origin", place), Of("BoxExtent", place), Real("SphereRadius") })), Of("LocalToWorld", matrix),
                                          Of("BrushAggGeom", t.Structure("KAggregateGeom", { t.List("ConvexElems", "StructProperty", hull) })) });
        t.Class("Volume", actor, { One("BrushComponent", root) }), t.Class("Texture2D", root, {});
        return m.Finish();
    }

    std::vector<uint8_t> Game()
    {
        Maker m;
        Builder build{ m };
        const int32_t anything = m.Import("Engine", "Object"), actor = m.Import("Engine", "Actor"), component = m.Import("Engine", "ActorComponent");
        Types t{ m, build, anything };
        const int32_t place = t.Structure("Vector", { Real("X"), Real("Y"), Real("Z") }), colour = t.Structure("Color", { Byte("B"), Byte("G"), Byte("R"), Byte("A") }), two = t.Structure("Vector2D", { Real("X"), Real("Y") });
        const int32_t guid = t.Structure("Guid", { Whole("A"), Whole("B"), Whole("C"), Whole("D") }), box = t.Structure("Box", { Of("Min", place), Of("Max", place), Byte("IsValid") });
        const auto given = [](Member v) { return v.flags |= kParameter, v; };
        const auto with = [&](const char* name, int32_t parent, std::vector<Member> members, std::vector<std::pair<const char*, std::vector<Member>>> functions) {
            const int32_t cls = m.Add("Class", name, 0);
            std::vector<std::pair<const char*, int32_t>> all;
            for (auto& [function, parameters] : functions)
                all.push_back({ function, build.Add(cls, function, 0, kDefined | kNative, std::move(parameters), nullptr).object });
            m.PutName(m.Data(build.AddClass(name, parent, members, all, 0, "None", cls).defaults), "None");
            return cls;
        };
        t.Class("SHPlayerController", m.Import("Engine", "PlayerController"), {});
        const int32_t person = t.Class("SHPawn", m.Import("Engine", "Pawn"), {}), dying = m.Add("State", "Dying", person); // state Dying {}
        Code none{ m, {} };
        none.Do(Op::EndOfScript), build.Begin(dying, false, 0, &none);
        m.Data(dying).U32(~0u), m.Data(dying).U16(0xFFFF), m.Data(dying).U32(0), m.Data(dying).U32(0), m.Data(person).Set32(12, uint32_t(dying));
        t.Class("SHWorldState", anything, { Of("WorldType", t.Structure("WorldTypeInfo", { Byte("Current") })) });
        t.Class("SHGameInfo", actor, { One("MapWorker", anything), One("WorldState", anything), Byte("SHGameDifficulty") });
        t.Class("SHObjective", actor, { Of("Record", t.Structure("ObjectiveRecord", { Byte("State") })) });
        with("SHMap", anything, { Flag("bNeedDeduceCurrentMap"), Flag("bDirty") }, { { "OnMapVolumeTouched", { given(Of("VolumeID", guid)), given(One("Volume", anything)) } } });
        t.Class("SHMapVolume", m.Import("Engine", "Volume"), { One("Map", anything), Byte("MapType"), Byte("ExploreType"), Named("MapBoundaries"), Real("IconScale"), Real("DirectionOffset"), Of("VolumeID", guid) });
        const int32_t icon = t.Structure("MapIconInfo", { One("Resource", anything), Of("Scale", two), Real("Rotation"), Of("Color", colour) });
        const int32_t mark = with("SHMapComponent", component, { t.List("Resources", "StructProperty", icon), Byte("DisplayIn"), Byte("ZOrder"), Byte("Visibility"), Flag("bIsExplored"), Flag("bIsHidden"), Flag("bNeedsSave"), Of("ComponentID", guid) },
                                  { { "Follow", {} }, { "IsTracker", { { "ReturnValue", "BoolProperty", kParameter | kResult } } } });
        t.Class("SHMapComponent_Door", mark, { t.Bytes_("ShowOnMapWhen"), Flag("bShowEvenNotUsedByPlayer") }), t.Class("SHMapComponent_Objective", mark, {}), t.Class("SHMapComponent_SHPawn", mark, {});
        const int32_t info = t.Structure("SHMapComponentInfo", { Of("ComponentID", guid), Of("BestVolumeID", guid), Byte("DisplayIn"), Of("Location", place), One("Resource", anything), Of("Scale", two), Byte("ZOrder"), Real("Rotation"), Of("Color", colour),
                                                                 Flag("bExplored"), Flag("bHidden"), Flag("bNeedsSave") });
        const int32_t area = t.Structure("SHMapVolumeInfo", { Of("VolumeID", guid), Flag("bIsLoaded"), Flag("bIsExplored"), Of("Boundaries", box), One("Map", anything), Byte("MapType"), Named("MapBoundaries"), Byte("ExploreType"), Real("IconScale"), Real("DirectionOffset") });
        const int32_t collected = t.Structure("SHMapInfo", { { "PathName", "StrProperty" }, t.List("Volumes", "StructProperty", guid), t.List("Boundaries", "NameProperty") });
        with("SHMapWorker", anything,
             { Of("Volumes", t.Structure("SHMapVolumes", { t.List("Infos", "StructProperty", area), t.Things("Registered"), Of("ActiveVolumeID", guid), Flag("bDirty") })),
               Of("Components", t.Structure("SHMapComponents", { t.List("Infos", "StructProperty", info), t.Things("Registered"), Flag("bDirty") })), Flag("bForceUpdate"), Real("UpdateDelay"), { "__OnMapVolumeTouched__Delegate", "DelegateProperty" },
               { "__OnMapVolumeRegistered__Delegate", "DelegateProperty" }, { "__OnMapVolumeUnregistered__Delegate", "DelegateProperty" }, t.List("CollectedMaps", "StructProperty", collected) },
             { { "Tick", { given(Real("DeltaTime")) } } });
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
        RegisterMap(machine, state);
        const auto in = [&](ScriptObject& o, const char16_t* n) -> ScriptObject*& { return Field<ScriptObject*>(machine, o, n); };
        const auto yes = [&](ScriptObject& o, const char16_t* n) -> bool& { return Field<bool>(machine, o, n); };
        const auto byte = [&](ScriptObject& o, const char16_t* n) -> uint8_t& { return Field<uint8_t>(machine, o, n); };
        const auto at = [&](ScriptObject& o) -> Vector& { return Field<Vector>(machine, o, u"Location"); };
        const auto refused = [](const auto& what) {
            try
            {
                what();
            }
            catch (const NotWritten&)
            {
                return true;
            }
            return false;
        };
        int made = 0;
        const auto make = [&](const char16_t* kind) -> ScriptObject& {
            const std::string number = std::to_string(made++);
            return *world.Create(program.Find(kind), u"thing" + std::u16string(number.begin(), number.end()));
        };
        const auto more = [&](const Members& of, const char16_t* n) -> std::byte* {
            ScriptArray& a = of.Get<ScriptArray>(n);
            InsertInArray(of.ElementOf(n), a, a.count, 1);
            return a.data + size_t(a.count - 1) * of.ElementOf(n).element_size;
        };

        ScriptObject &info = make(u"Engine.WorldInfo"), &game = make(u"SHGame.SHGameInfo"), &maps = make(u"SHGame.SHMapWorker"), &worlds = make(u"SHGame.SHWorldState");
        ScriptObject &player = make(u"SHGame.SHPlayerController"), &hero = make(u"SHGame.SHPawn"), &sheet = make(u"Engine.Texture2D"), &page = make(u"SHGame.SHMap");
        state.levels.resize(1), state.levels[0].actors = { &info }, state.playing = true;
        in(info, u"Game") = &game, in(game, u"MapWorker") = &maps, in(game, u"WorldState") = &worlds, in(info, u"ControllerList") = &player;
        const Members areas = Inside(machine, maps, u"Volumes"), marks = Inside(machine, maps, u"Components");
        const auto look = [&](float seconds) { machine.Call(maps, *machine.FindFunction(maps, machine.NameFrom(u"Tick")), reinterpret_cast<std::byte*>(&seconds), nullptr); };
        const auto number = [](int32_t n) { return n ? Number{ n, 0, 0, 1 } : Number{}; };
        const auto area = [&](int32_t i) { return areas.InList(u"Infos", i); };
        const auto best = [&](int32_t i) { return marks.InList(u"Infos", i).Get<Number>(u"BestVolumeID")[0]; };
        const auto active = [&] { return areas.Get<Number>(u"ActiveVolumeID")[0]; };

        // An area: a box of a middle and a size to each side, whose brush lies 100 further along x than the numbers in it say
        const auto add_area = [&](int32_t n, Vector middle, Vector size) -> ScriptObject& {
            ScriptObject &volume = make(u"SHGame.SHMapVolume"), &brush = make(u"Engine.BrushComponent");
            in(volume, u"BrushComponent") = &brush, Field<Number>(machine, volume, u"VolumeID") = number(n);
            Matrix& shift = Field<Matrix>(machine, brush, u"LocalToWorld");
            shift.m = { { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 }, { 100, 0, 0, 1 } } };
            Inside(machine, brush, u"Bounds").Get<Vector>(u"Origin") = middle, Inside(machine, brush, u"Bounds").Get<Vector>(u"BoxExtent") = size;
            const Members shape = Inside(machine, brush, u"BrushAggGeom");
            more(shape, u"ConvexElems");
            const Members hull = shape.InList(u"ConvexElems", 0);
            for (int k = 0; k < 8; k++)
                *reinterpret_cast<Vector*>(more(hull, u"VertexData")) = { middle.x - 100 + (k & 1 ? size.x : -size.x), middle.y + (k & 2 ? size.y : -size.y), middle.z + (k & 4 ? size.z : -size.z) };
            for (int32_t corner : { 0, 1, 2, 1, 3, 2, 4, 5, 6, 5, 7, 6, 0, 1, 4, 1, 5, 4, 2, 3, 6, 3, 7, 6, 0, 2, 4, 2, 6, 4, 1, 3, 5, 3, 7, 5 })
                *reinterpret_cast<int32_t*>(more(hull, u"FaceTriData")) = corner;
            *reinterpret_cast<ScriptObject**>(more(areas, u"Registered")) = &volume;
            more(areas, u"Infos");
            const Members entry = area(areas.Get<ScriptArray>(u"Infos").count - 1);
            entry.Get<Number>(u"VolumeID") = number(n), entry.Get<bool>(u"bIsLoaded") = true;
            const Members bounds = entry.Inside(u"Boundaries");
            bounds.Get<Vector>(u"Min") = { middle.x - size.x, middle.y - size.y, middle.z - size.z }, bounds.Get<Vector>(u"Max") = middle + size;
            return volume;
        };
        const auto add_mark = [&](const char16_t* kind, int32_t n, uint8_t in_all, ScriptObject& owner) -> ScriptObject& {
            ScriptObject& mark = make(kind);
            in(mark, u"Owner") = in(mark, u"Outer") = &owner, yes(mark, u"bAttached") = true, byte(mark, u"Visibility") = 2, byte(mark, u"DisplayIn") = in_all, Field<Number>(machine, mark, u"ComponentID") = number(n);
            EnterMap(machine, state, mark);
            return mark;
        };
        // What an area has: each mark's number and whether it was shown
        const auto has = [&](int32_t n, std::vector<std::pair<int32_t, int32_t>> all) {
            const auto& pairs = state.map_contents[number(n)];
            return pairs.size() == all.size() && std::equal(pairs.begin(), pairs.end(), all.begin(), [&](const auto& a, const auto& b) { return a.first == number(b.first) && a.second == b.second; });
        };

        // When it is due
        Field<float>(machine, maps, u"UpdateDelay") = 0.2f;
        look(0.0f);
        Expect(state.map_time == 0.0f, "the map is due at first");
        look(0.1f);
        Expect(state.map_time == 0.1f, "then only after a while");
        look(0.1f);
        Expect(state.map_time == 0.0f, "which is over");
        yes(maps, u"bForceUpdate") = true, look(0.1f);
        Expect(state.map_time == 0.0f && !yes(maps, u"bForceUpdate"), "or when something changed");
        areas.Get<bool>(u"bDirty") = true, look(0.1f);
        const bool one = state.map_time == 0.0f && !areas.Get<bool>(u"bDirty");
        marks.Get<bool>(u"bDirty") = true, look(0.1f);
        Expect(one && state.map_time == 0.0f && !marks.Get<bool>(u"bDirty"), "in the areas or the marks");

        // Which area a mark is in
        ScriptObject &town = add_area(1, { 0, 0, 0 }, { 1000, 1000, 1000 }), &house = add_area(2, { 500, 0, 0 }, { 100, 100, 100 });
        ScriptObject &lamp = make(u"Engine.Actor"), &light = add_mark(u"SHGame.SHMapComponent", 11, 0, lamp), &sign = make(u"Engine.Actor"), &words = add_mark(u"SHGame.SHMapComponent", 12, 1, sign);
        const auto update = [&] { yes(maps, u"bForceUpdate") = true, look(0.0f); };
        at(lamp) = { 450, 0, 0 }, at(sign) = { 550, 0, 0 };
        in(town, u"Map") = &sheet, byte(town, u"MapType") = 3, Field<float>(machine, town, u"IconScale") = 0.5f, Field<float>(machine, town, u"DirectionOffset") = 90.0f, Field<ScriptName>(machine, town, u"MapBoundaries") = machine.NameFrom(u"Edges");
        area(0).Inside(u"Boundaries").Get<uint8_t>(u"IsValid") = 0;
        update();
        Expect(best(0) == 2 && has(2, { { 11, 1 } }) && has(1, {}), "a mark is in the smallest area around it");
        Expect(best(1) == 0, "one for every area has no best one, and is in none that the player doesn't know");
        const Members first = area(0);
        Expect(first.Get<ScriptObject*>(u"Map") == &sheet && first.Get<uint8_t>(u"MapType") == 3 && first.Get<float>(u"IconScale") == 0.5f && first.Get<float>(u"DirectionOffset") == 90.0f && first.Get<ScriptName>(u"MapBoundaries") == machine.NameFrom(u"Edges") &&
                   first.Inside(u"Boundaries").Get<uint8_t>(u"IsValid") == 1 && first.Inside(u"Boundaries").Get<Vector>(u"Min") == Vector{ -1000, -1000, -1000 } && first.Inside(u"Boundaries").Get<Vector>(u"Max") == Vector{ 1000, 1000, 1000 },
               "what an area says of itself is noted");
        area(0).Get<bool>(u"bIsExplored") = area(1).Get<bool>(u"bIsExplored") = true, update();
        Expect(has(1, { { 12, 1 } }) && has(2, { { 11, 1 }, { 12, 1 } }), "it is in each that the player knows");
        at(lamp).x = 601, update();
        Expect(best(0) == 1 && has(2, { { 12, 1 } }) && has(1, { { 11, 1 }, { 12, 1 } }), "a mark that moved is in another one");
        at(lamp).x = 5000, update();
        Expect(best(0) == 0 && has(1, { { 12, 1 } }), "or in none");
        at(lamp).x = 500, yes(house, u"bHidden") = true, update();
        Expect(best(0) == 1 && has(2, {}), "hidden areas don't count");
        yes(house, u"bHidden") = false, update();
        Expect(best(0) == 1, "one that stays keeps its area");
        at(lamp).y = 1, update();
        Expect(best(0) == 2, "until it moves");
        area(1).Get<bool>(u"bIsLoaded") = false, at(sign).x = -900, update();
        Expect(has(2, { { 11, 1 }, { 12, 1 } }) && has(1, { { 12, 1 } }), "nothing changes in an area whose level is away");
        area(1).Get<bool>(u"bIsLoaded") = true, at(sign).x = 550;

        // A part that doesn't fill its box: without the corner at the greatest x, y and z
        {
            const Members hull = Inside(machine, *in(house, u"BrushComponent"), u"BrushAggGeom").InList(u"ConvexElems", 0);
            ScriptArray &points = hull.Get<ScriptArray>(u"VertexData"), &faces = hull.Get<ScriptArray>(u"FaceTriData");
            const Vector corner = reinterpret_cast<Vector*>(points.data)[7];
            const std::vector<int32_t> before(reinterpret_cast<int32_t*>(faces.data), reinterpret_cast<int32_t*>(faces.data) + faces.count);
            ResizeArray(hull.ElementOf(u"VertexData"), points, 7), ResizeArray(hull.ElementOf(u"FaceTriData"), faces, 0);
            for (int32_t c : { 0, 1, 2, 1, 3, 2, 4, 5, 6, 0, 1, 4, 1, 5, 4, 2, 3, 6, 0, 2, 4, 2, 6, 4, 1, 3, 5, 3, 5, 6, 0, 0, 0 })
                *reinterpret_cast<int32_t*>(more(hull, u"FaceTriData")) = c;
            at(lamp) = { 540, 40, 40 }, update();
            const bool outside = best(0) == 1;
            at(lamp) = { 520, 20, 20 }, update();
            Expect(outside && best(0) == 2, "an area has the shape of its brush");
            ResizeArray(hull.ElementOf(u"FaceTriData"), faces, 0), at(lamp).y = 21, update();
            Expect(best(0) == 1, "a part without faces has no inside");
            *reinterpret_cast<Vector*>(more(hull, u"VertexData")) = corner;
            for (int32_t c : before)
                *reinterpret_cast<int32_t*>(more(hull, u"FaceTriData")) = c;
            at(lamp) = { 500, 0, 0 }, update();
        }

        Vector& extent = Inside(machine, *in(house, u"BrushComponent"), u"Bounds").Get<Vector>(u"BoxExtent");
        for (float Vector::*way : { &Vector::x, &Vector::y, &Vector::z })
            for (float side : { -50.0f, 50.0f })
            {
                extent.*way = 40, at(lamp).*way += side, update();
                const bool outside = best(0) == 1;
                extent.*way = 100, at(lamp).*way -= side, update();
                Expect(outside && best(0) == 2, "nothing is in an area that is outside its box");
            }

        add_area(3, { 500, 0, 0 }, { 300, 300, 300 }), at(lamp).y = 2, update();
        Expect(best(0) == 2, "the smallest area may come first");

        // Areas come and go with their levels
        {
            ScriptArray &here = areas.Get<ScriptArray>(u"Registered"), &known = areas.Get<ScriptArray>(u"Infos");
            const int32_t before = here.count, before_known = known.count;
            LeaveMapArea(machine, state, house);
            const bool gone = here.count == before - 1 && known.count == before_known && !area(1).Get<bool>(u"bIsLoaded") && areas.Get<bool>(u"bDirty");
            EnterMapArea(machine, state, house);
            Expect(gone && here.count == before - 1 && !area(1).Get<bool>(u"bIsLoaded"), "an area without a map does not come back");
            in(house, u"Map") = &sheet, EnterMapArea(machine, state, house);
            Expect(here.count == before && known.count == before_known && area(1).Get<bool>(u"bIsLoaded"), "one with a map does, once");
            Number& its = Field<Number>(machine, house, u"VolumeID");
            const Number old = std::exchange(its, Number{});
            area(1).Get<bool>(u"bIsLoaded") = false, machine.ClearWarnings(), EnterMapArea(machine, state, house), its = old;
            Expect(!area(1).Get<bool>(u"bIsLoaded") && !machine.Warnings().empty(), "but not without its number");
            ScriptObject*& played = in(info, u"Game");
            ScriptObject* const game_before = std::exchange(played, nullptr);
            EnterMapArea(machine, state, house), LeaveMapArea(machine, state, house), played = game_before;
            Expect(here.count == before, "without a game there is no map");
            EnterMapArea(machine, state, house), in(house, u"Map") = nullptr, update();
        }

        // Whether it was shown
        const auto shown = [&](int32_t n) {
            update();
            for (const auto& [mark, was] : state.map_contents[number(2)])
                if (mark == number(n))
                    return was;
            return -1;
        };
        byte(light, u"Visibility") = 1;
        Expect(shown(11) == 1, "what was once shown stays so");
        yes(lamp, u"bHidden") = true;
        Expect(shown(11) == 0, "unless its owner is hidden");
        yes(lamp, u"bHidden") = false;
        Expect(shown(11) == 0, "one that the player hasn't found is not shown");
        yes(light, u"bIsExplored") = true;
        Expect(shown(11) == 1, "one that they have is");
        const auto forget = [&] { state.map_contents.clear(); };
        forget(), yes(light, u"bIsHidden") = true;
        Expect(shown(11) == 0, "a hidden one is not");
        yes(light, u"bIsHidden") = false, yes(light, u"bAttached") = false, forget();
        Expect(shown(11) == 0, "one that is not in the world stays as it was");
        yes(light, u"bAttached") = true;
        const auto other_world = [&](bool other) { Inside(machine, worlds, u"WorldType").Get<uint8_t>(u"Current") = other; };
        ScriptObject &someone = make(u"SHGame.SHPawn"), &task = make(u"SHGame.SHObjective"), &goal = add_mark(u"SHGame.SHMapComponent_Objective", 14, 0, task);
        add_mark(u"SHGame.SHMapComponent_SHPawn", 13, 0, someone), at(someone) = at(task) = { 500, 0, 0 }, Field<int32_t>(machine, someone, u"Health") = 1;
        other_world(true);
        Expect(shown(13) == 0 && shown(11) == 1, "people are not on the map of the other world");
        other_world(false);
        uint8_t& done = Inside(machine, task, u"Record").Get<uint8_t>(u"State");
        done = 2, forget();
        const int32_t over = shown(14);
        done = 1;
        Expect(shown(13) == 1 && over == 0 && shown(14) == 1, "nor tasks that are over");
        machine.StartStates(someone), someone.state->state = machine.FindState(someone, machine.NameFrom(u"Dying"));
        Expect(shown(13) == 0, "nor those who are dying");
        in(goal, u"Owner") = &lamp, forget();
        Expect(shown(14) == 0, "nor what is no task");
        in(goal, u"Owner") = &task;

        // Where the player is
        Expect(active() == 0, "without a body the player is nowhere");
        in(player, u"Pawn") = &hero, at(hero) = { 0, 500, 0 }, update();
        Expect(active() == 1, "the player is in an area");
        ScriptDelegate& wanted = Field<ScriptDelegate>(machine, maps, u"__OnMapVolumeTouched__Delegate");
        wanted.object = &page, wanted.function = machine.NameFrom(u"OnMapVolumeTouched");
        update();
        const bool quiet = !yes(page, u"bDirty");
        at(hero) = { 500, 0, 0 }, update();
        Expect(quiet && active() == 2 && yes(page, u"bDirty") && yes(page, u"bNeedDeduceCurrentMap"), "the diary turns its page when it is another one");
        at(hero).x = 7000, update();
        Expect(active() == 2, "outside of all, it is still the last");
        const auto call = [&](ScriptObject& o, const char16_t* n) { bool result = false; machine.Call(o, *machine.FindFunction(o, machine.NameFrom(n)), nullptr, reinterpret_cast<std::byte*>(&result)); return result; };
        at(sign) = { 0, 0, 0 };
        const bool before = call(words, u"IsTracker");
        call(words, u"Follow"), update();
        Expect(!before && call(words, u"IsTracker") && !call(light, u"IsTracker") && active() == 1, "or a mark says where the player is");
        LeaveMap(machine, state, words), at(hero).x = 500, update();
        Expect(!state.followed && active() == 2, "until it is gone");
        area(1).Get<bool>(u"bIsExplored") = false, at(hero).y = 1, update();
        Expect(active() == 1, "an area that the player doesn't know is no place for them");
        area(1).Get<uint8_t>(u"ExploreType") = 1, update();
        Expect(active() == 2, "but one that they may find by going there is");
        in(house, u"Map") = &sheet;
        Expect(refused(update), "getting its map there is not written");
        area(1).Get<bool>(u"bIsExplored") = true, wanted.function = machine.NameFrom(u"Nothing"), at(hero) = { 0, 500, 0 };
        try
        {
            update();
            Expect(false, "somebody who can't hear it");
        }
        catch (const ScriptError&)
        {
            Expect(true, "somebody who can't hear it");
        }
        other_world(true), update();
        Expect(areas.Get<Number>(u"ActiveVolumeID") == Number{}, "in the other world the player is nowhere");

        // Areas and marks that are no more
        other_world(false), in(player, u"Pawn") = nullptr, *reinterpret_cast<ScriptObject**>(areas.Get<ScriptArray>(u"Registered").data) = nullptr;
        at(lamp) = { -500, 0, 0 }, update();
        Expect(best(0) == 0, "an area that is gone has nothing in it");
        in(game, u"WorldState") = nullptr, in(light, u"Owner") = nullptr;
        Expect(refused(update), "a mark that nobody has is not written");
    }
    catch (const std::exception& e)
    {
        Expect(false, e.what());
    }
    std::printf("%d failures\n", g_failures);
    return g_failures ? 1 : 0;
}
