#include "map_marks.h"

#include "reach.h"
#include "components.h"
#include "doors.h"
#include "film_texts.h"
#include "interface_films.h"
#include "level_steps.h"
#include "notices.h"
#include "playback.h"
#include "scalar_math.h"
#include "sequences.h"
#include "statistics.h"
#include "text.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>

namespace Native
{
    using namespace Steps;

    // 82ACE4E0. The original comes closer to each convex part step by step (82788EF8), and stops when it is 0.002 away. This asks on which side
    // of the part's faces the place is; the original misses about 1 place in 19,000 inside, as its steps go round in circles there.
    bool IsInside(ScriptMachine& m, ScriptObject& area, const Vector& place)
    {
        ScriptObject& brush = *m.Use(Field<ScriptObject*>(m, area, u"BrushComponent"));
        const Members bounds = Inside(m, brush, u"Bounds");
        const Vector &centre = bounds.Get<Vector>(u"Origin"), &extent = bounds.Get<Vector>(u"BoxExtent");
        if (!(place.x > centre.x - extent.x && place.x < centre.x + extent.x && place.y > centre.y - extent.y && place.y < centre.y + extent.y && place.z > centre.z - extent.z && place.z < centre.z + extent.z))
            return false; // 82463CF8
        const Matrix& at = Field<Matrix>(m, brush, u"LocalToWorld");
        const Members shape = Inside(m, brush, u"BrushAggGeom");
        for (int32_t i = shape.Get<ScriptArray>(u"ConvexElems").count; i-- > 0;)
        {
            const Members part = shape.InList(u"ConvexElems", i);
            const ScriptArray &points = part.Get<ScriptArray>(u"VertexData"), &faces = part.Get<ScriptArray>(u"FaceTriData");
            std::vector<Vector> corners;
            Vector middle;
            for (int32_t k = 0; k < points.count; k++)
            {
                const Vector& p = reinterpret_cast<const Vector*>(points.data)[k];
                const auto along = [&](size_t n) { return p.x * at.m[0][n] + p.y * at.m[1][n] + p.z * at.m[2][n] + at.m[3][n]; };
                corners.push_back({ along(0), along(1), along(2) });
                middle = middle + corners.back();
            }
            const float share = 1.0f / float(corners.size());
            middle = { middle.x * share, middle.y * share, middle.z * share };
            bool inside = faces.count >= 3;
            for (int32_t k = 0; k + 2 < faces.count && inside; k += 3)
            {
                const auto corner = [&](int32_t n) { return corners.at(size_t(reinterpret_cast<const int32_t*>(faces.data)[k + n])); };
                const Vector a = corner(0), b = corner(1), c = corner(2), u{ b.x - a.x, b.y - a.y, b.z - a.z }, v{ c.x - a.x, c.y - a.y, c.z - a.z };
                Vector out{ u.y * v.z - u.z * v.y, u.z * v.x - u.x * v.z, u.x * v.y - u.y * v.x };
                if (!out.Normalize())
                    continue;
                const auto beyond = [&](const Vector& p) { return out.x * (p.x - a.x) + out.y * (p.y - a.y) + out.z * (p.z - a.z); };
                inside = (beyond(middle) > 0.0f ? -beyond(place) : beyond(place)) <= 0.002f;
            }
            if (inside)
                return true;
        }
        return false;
    }

    namespace
    {
        using MapNumber = EngineState::MapNumber; // by which a mark is known, also in saved games
        constexpr MapNumber kNone{};

        bool IsInTemplate(ScriptMachine& m, ScriptObject* o)
        {
            for (; o && m.Use(o)->type; o = Field<ScriptObject*>(m, *o, u"Outer")) // what has no variables is the package
                if (o->is_template)
                    return true;
            return false;
        }


        ScriptObject* Maps(ScriptMachine& m, EngineState& state) // 82ACED00
        {
            ScriptObject* game = WorldInfo(state) ? GameOf(m, state) : nullptr;
            return game ? Field<ScriptObject*>(m, *game, u"MapWorker") : nullptr;
        }

        // 829C6860: a number that nothing else has, from the time of day and from a clock that counts faster
        MapNumber NewNumber()
        {
            using namespace std::chrono;
            const auto now = floor<milliseconds>(system_clock::now());
            const auto today = floor<days>(now);
            const year_month_day date(today);
            const hh_mm_ss time(now - today);
            const auto pair = [](auto low, auto high) { return int32_t(uint32_t(low) | uint32_t(high) << 16); };
            return { pair(unsigned(date.day()), time.hours().count()), pair(unsigned(date.month()), time.seconds().count()), pair(time.subseconds().count(), time.minutes().count()),
                     int32_t(date.year()) ^ int32_t(uint32_t(steady_clock::now().time_since_epoch().count())) };
        }

        // Whether it belongs to somebody, once the game is played
        bool IsUsed(ScriptMachine& m, EngineState& state, ScriptObject& mark)
        {
            return !IsInTemplate(m, &mark) && (!state.playing || (Field<ScriptObject*>(m, mark, u"Owner") && Field<ScriptObject*>(m, mark, u"Outer")));
        }

        // 82ADB348: the task that it stands for. The original remarks on any other owner.
        ScriptObject* TaskOf(ScriptMachine& m, ScriptObject& mark)
        {
            ScriptObject* owner = Field<ScriptObject*>(m, mark, u"Owner");
            ScriptObject* task = As(m, owner, u"SHGame.SHObjective");
            if (owner && !task)
                m.Warn("a mark for a task on something else");
            return task;
        }
        uint8_t StateOf(ScriptMachine& m, ScriptObject& task) { return Inside(m, task, u"Record").Get<uint8_t>(u"State"); }

        bool Shows(ScriptMachine& m, ScriptObject& mark, const char16_t* what, bool otherwise) { return Field<uint8_t>(m, mark, u"Visibility") ? Field<bool>(m, mark, what) : otherwise; }

        // Function 368
        bool IsSaved(ScriptMachine& m, ScriptObject& mark)
        {
            if (Is(m, mark, u"SHGame.SHMapComponent_Door")) // 82B2BE78
                return Shows(m, mark, u"bNeedsSave", false) || Shows(m, mark, u"bIsExplored", false);
            if (Is(m, mark, u"SHGame.SHMapComponent_Objective")) // 82ACB948
            {
                ScriptObject* task = TaskOf(m, mark);
                return task && StateOf(m, *task) < 2 && Shows(m, mark, u"bNeedsSave", false);
            }
            if (Is(m, mark, u"SHGame.SHMapComponent_SHPawn")) // 82C131F8
            {
                ScriptObject* person = As(m, Field<ScriptObject*>(m, mark, u"Owner"), u"SHGame.SHPawn");
                return person && Field<int32_t>(m, *person, u"Health") > 0 && Shows(m, mark, u"bNeedsSave", false);
            }
            return Shows(m, mark, u"bNeedsSave", false);
        }

        // 82B34790: the door that it stands for
        ScriptObject* DoorOf(ScriptMachine& m, ScriptObject& mark)
        {
            ScriptObject* owner = Field<ScriptObject*>(m, mark, u"Owner");
            ScriptObject* door = As(m, owner, u"SHGame.Door");
            if (owner && !door)
                m.Warn("a mark for a door on something else");
            return door;
        }

        // Function 380: which of its pictures it shows
        int32_t PictureOf(ScriptMachine& m, EngineState& state, ScriptObject& mark)
        {
            if (Is(m, mark, u"SHGame.SHMapComponent_Objective")) // 82ACB898
            {
                if (ScriptObject* game = GameOf(m, state))
                    if (GameDifficulty(m, state, *game) == 2)
                        return 0;
                ScriptObject* task = TaskOf(m, mark);
                return task && StateOf(m, *task) == 0 ? 0 : 1;
            }
            if (Is(m, mark, u"SHGame.SHMapComponent_SmashableActor")) // 82B17E68
            {
                ScriptObject* thing = As(m, Field<ScriptObject*>(m, mark, u"Owner"), u"SHGame.SmashableActor");
                if (!thing)
                    throw NotWritten("a mark for something to break on something else");
                return Field<uint8_t>(m, *thing, u"State") == 2;
            }
            if (Is(m, mark, u"SHGame.SHMapComponent_Door"))
            {
                ScriptObject* door = DoorOf(m, mark);
                return door ? PictureOfDoor(m, state, *door, Field<bool>(m, mark, u"bShowEvenNotUsedByPlayer")) : 0;
            }
            return Field<ScriptArray>(m, mark, u"Resources").count > 0 ? 0 : -1; // 82ACDA90
        }

        // Function 372
        Vector PlaceOf(ScriptMachine& m, EngineState& state, ScriptObject& mark)
        {
            if (ScriptObject* const door = Is(m, mark, u"SHGame.SHMapComponent_Door") ? DoorOf(m, mark) : nullptr)
                return IconOfDoor(m, state, *door); // 82B2BD90
            ScriptObject* owner = Field<ScriptObject*>(m, mark, u"Owner");
            if (!owner)
                throw NotWritten("the place of a mark that nobody has");
            return Field<Vector>(m, *owner, u"Location"); // 82ACDA28
        }

        // 82ACE928: what the list says of a mark that is in the world. Whether it has moved.
        bool Describe(ScriptMachine& m, EngineState& state, const Members& entry, ScriptObject& mark)
        {
            if (!Field<bool>(m, mark, u"bAttached"))
                return false;
            const ScriptArray& pictures = Field<ScriptArray>(m, mark, u"Resources");
            const int32_t which = PictureOf(m, state, mark);
            const bool any = which >= 0 && which < pictures.count;
            ScriptObject* owner = Field<ScriptObject*>(m, mark, u"Owner");
            if (!owner)
                throw NotWritten("the place of a mark that nobody has");
            Vector& place = entry.Get<Vector>(u"Location");
            const Vector before = place;
            place = PlaceOf(m, state, mark);
            using Two = std::array<float, 2>;
            using Colour = std::array<uint8_t, 4>;
            if (any)
            {
                const Members picture = InList(m, mark, u"Resources", pictures, which);
                entry.Get<ScriptObject*>(u"Resource") = picture.Get<ScriptObject*>(u"Resource");
                entry.Get<Colour>(u"Color") = picture.Get<Colour>(u"Color");
                entry.Get<Two>(u"Scale") = picture.Get<Two>(u"Scale");
            }
            else
            {
                entry.Get<ScriptObject*>(u"Resource") = nullptr;
                entry.Get<Colour>(u"Color") = { 255, 255, 255, 255 };
                entry.Get<Two>(u"Scale") = {};
            }
            entry.Get<uint8_t>(u"ZOrder") = Field<uint8_t>(m, mark, u"ZOrder");
            float turn = pictures.count > 0 ? InList(m, mark, u"Resources", pictures, 0).Get<float>(u"Rotation") : 0.0f;
            if (Is(m, mark, u"SHGame.SHMapComponent_SHPawn")) // 82C131A0: people look somewhere
                turn = MulAdd(float(Field<Rotator>(m, *owner, u"Rotation").yaw), 0x1.680168p-8f, turn);
            if (Is(m, mark, u"SHGame.SHMapComponent_Door")) // 82B2BDF0
            {
                PictureOf(m, state, mark); // it looks for both again, and may remark on the owner again
                turn = any ? InList(m, mark, u"Resources", pictures, which).Get<float>(u"Rotation") : 0.0f;
                if (ScriptObject* const door = DoorOf(m, mark))
                    turn = MulAdd(float(Field<Rotator>(m, *door, u"Rotation").yaw), 0x1.680168p-8f, turn) + 90.0f;
            }
            entry.Get<float>(u"Rotation") = turn;
            entry.Get<uint8_t>(u"DisplayIn") = Field<uint8_t>(m, mark, u"DisplayIn");
            entry.Get<bool>(u"bExplored") = Shows(m, mark, u"bIsExplored", false);
            entry.Get<bool>(u"bHidden") = Shows(m, mark, u"bIsHidden", true);
            entry.Get<bool>(u"bNeedsSave") = IsSaved(m, mark);
            return !(place == before);
        }

        int32_t Find(const Members& marks, const MapNumber& number)
        {
            for (int32_t i = 0; i < marks.Get<ScriptArray>(u"Infos").count; i++)
                if (marks.InList(u"Infos", i).Get<MapNumber>(u"ComponentID") == number)
                    return i;
            return -1;
        }

        // 82B931D0: which of the game's worlds it is now; 1 is the other one
        uint8_t WorldNow(ScriptMachine& m, EngineState& state)
        {
            ScriptObject* game = GameOf(m, state);
            return game ? Inside(m, *m.Use(Field<ScriptObject*>(m, *game, u"WorldState")), u"WorldType").Get<uint8_t>(u"Current") : uint8_t(0);
        }

        // Function 360, of a mark that is in the world: whether nobody would see its owner
        bool IsAway(ScriptMachine& m, ScriptObject& mark) // 82ACD960
        {
            ScriptObject* owner = Field<ScriptObject*>(m, mark, u"Owner");
            return !owner || m.StateName(*m.Use(owner)) == m.NameFrom(u"Dying") || Field<bool>(m, *owner, u"bHidden");
        }

        // Function 340: whether a map of a kind shows the mark
        bool ShowsOn(ScriptMachine& m, EngineState& state, ScriptObject& mark, uint8_t world)
        {
            if (Is(m, mark, u"SHGame.SHMapComponent_SHPawn") && world == 1) // 82C13188
                return false;
            if (Is(m, mark, u"SHGame.SHMapComponent_Objective")) // 82ACB840
                if (ScriptObject* task = TaskOf(m, mark); !task || StateOf(m, *task) >= 2)
                    return false;
            constexpr uint8_t kAlways = 2;
            if (Shows(m, mark, u"bIsHidden", true) || (Field<uint8_t>(m, mark, u"Visibility") != kAlways && !Field<bool>(m, mark, u"bIsExplored"))) // 82ACD8D8
                return false;
            if (!Is(m, mark, u"SHGame.SHMapComponent_Door")) // 82B2BCE0
                return true;
            if (!DoorOf(m, mark))
                return false;
            const ScriptArray& when = Field<ScriptArray>(m, mark, u"ShowOnMapWhen");
            const auto* first = reinterpret_cast<const uint8_t*>(when.data);
            return std::find(first, first + when.count, uint8_t(PictureOf(m, state, mark))) != first + when.count;
        }

        // 82ACF8B0: an area of the map, if its level is there
        ScriptObject* AreaNumbered(ScriptMachine& m, const Members& areas, const MapNumber& number)
        {
            const ScriptArray& known = areas.Get<ScriptArray>(u"Registered");
            for (int32_t i = 0; i < known.count; i++)
                if (ScriptObject* one = m.Use(At(known, i)); one && Field<MapNumber>(m, *one, u"VolumeID") == number)
                    return one;
            return nullptr;
        }

        // 82ACFAD0: whether an area that the player knows, or that all may know, reaches around a place
        bool Reaches(ScriptMachine& m, const Members& areas, const Members& area, const Vector& place, bool any)
        {
            constexpr uint8_t kByEntering = 1;
            if (!area.Get<bool>(u"bIsExplored") && !any && area.Get<uint8_t>(u"ExploreType") != kByEntering)
                return false;
            ScriptObject* there = AreaNumbered(m, areas, area.Get<MapNumber>(u"VolumeID"));
            return there && !Field<bool>(m, *there, u"bHidden") && IsInside(m, *there, place);
        }

        // 82ACF9E8: the smallest area around a place, -1 if there is none
        int32_t AreaAround(ScriptMachine& m, const Members& areas, const Vector& place, bool any)
        {
            int32_t best = -1;
            const auto size = [&](int32_t i) {
                const Members box = areas.InList(u"Infos", i).Inside(u"Boundaries");
                const Vector &low = box.Get<Vector>(u"Min"), &high = box.Get<Vector>(u"Max");
                return (high.z - low.z) * (high.y - low.y) * (high.x - low.x);
            };
            for (int32_t i = 0; i < areas.Get<ScriptArray>(u"Infos").count; i++)
                if (Reaches(m, areas, areas.InList(u"Infos", i), place, any) && (best < 0 || !(size(best) < size(i))))
                    best = i;
            return best;
        }

        // 82ACE890: what the list says of an area whose level is there
        void DescribeArea(ScriptMachine& m, const Members& entry, ScriptObject& area)
        {
            const Members bounds = Inside(m, *m.Use(Field<ScriptObject*>(m, area, u"BrushComponent")), u"Bounds"), box = entry.Inside(u"Boundaries");
            const Vector &centre = bounds.Get<Vector>(u"Origin"), &extent = bounds.Get<Vector>(u"BoxExtent");
            box.Get<Vector>(u"Min") = { centre.x - extent.x, centre.y - extent.y, centre.z - extent.z };
            box.Get<Vector>(u"Max") = centre + extent;
            box.Get<uint8_t>(u"IsValid") = 1;
            entry.Get<ScriptObject*>(u"Map") = Field<ScriptObject*>(m, area, u"Map");
            entry.Get<uint8_t>(u"MapType") = Field<uint8_t>(m, area, u"MapType");
            entry.Get<ScriptName>(u"MapBoundaries") = Field<ScriptName>(m, area, u"MapBoundaries");
            for (const char16_t* name : { u"IconScale", u"DirectionOffset" })
                entry.Get<float>(name) = Field<float>(m, area, name);
        }

        ScriptObject* MarkNumbered(ScriptMachine& m, const Members& marks, const MapNumber& number) // 82AD02E0
        {
            const ScriptArray& known = marks.Get<ScriptArray>(u"Registered");
            for (int32_t i = 0; i < known.count; i++)
                if (ScriptObject* one = m.Use(At(known, i)); one && Field<MapNumber>(m, *one, u"ComponentID") == number)
                    return one;
            return nullptr;
        }

        // 82AD0080: which marks are in an area. Those in only one area have it already; the others are in each that the player knows.
        void Gather(ScriptMachine& m, EngineState& state, const Members& areas, const Members& marks, const Members& area)
        {
            const MapNumber number = area.Get<MapNumber>(u"VolumeID");
            ScriptObject* there = AreaNumbered(m, areas, number);
            const uint8_t world = WorldNow(m, state);
            auto& contents = state.map_contents[number];
            const auto before = std::exchange(contents, {});
            for (int32_t i = 0; i < marks.Get<ScriptArray>(u"Infos").count; i++)
            {
                const Members entry = marks.InList(u"Infos", i);
                if (entry.Get<uint8_t>(u"DisplayIn") == 0 ? entry.Get<MapNumber>(u"BestVolumeID") != number
                                                         : !area.Get<bool>(u"bIsExplored") || !there || Field<bool>(m, *there, u"bHidden") || !IsInside(m, *there, entry.Get<Vector>(u"Location")))
                    continue;
                const MapNumber& own = entry.Get<MapNumber>(u"ComponentID");
                const auto is_own = [&](const auto& one) { return one.first == own; };
                const auto known = std::ranges::find_if(before, is_own);
                int32_t shown = known == before.end() ? 0 : known->second;
                if (ScriptObject* mark = MarkNumbered(m, marks, own); mark && Field<bool>(m, *mark, u"bAttached"))
                    shown = IsAway(m, *mark) ? 0 : shown | int32_t(ShowsOn(m, state, *mark, world)); // 82ACD868
                if (const auto twice = std::ranges::find_if(contents, is_own); twice != contents.end())
                    twice->second = shown;
                else
                    contents.push_back({ own, shown });
            }
        }

        // Who wants to know of something about the maps
        template <typename Fill> void TellListener(ScriptMachine& m, ScriptObject& maps, const char16_t* what, size_t parameters, const Fill& fill)
        {
            const ScriptDelegate wanted = Field<ScriptDelegate>(m, maps, what);
            ScriptObject* const who = wanted.object ? m.Use(wanted.object) : &maps;
            if (wanted.function == ScriptName{} || who->pending_kill) // 82344120
                return;
            const ScriptFunction* f = m.FindFunction(*who, wanted.function);
            if (!f || f->parameters.size() != parameters)
                throw ScriptError("nobody hears of what happens to the maps");
            m.Event(*who, *f, [&](std::byte* values) { fill(*f, values); });
        }

        // 82ACEF98: in which area the player is, and who wants to know
        void FindPlayer(ScriptMachine& m, EngineState& state, ScriptObject& maps)
        {
            const Members areas = Inside(m, maps, u"Volumes");
            MapNumber& active = areas.Get<MapNumber>(u"ActiveVolumeID");
            if (WorldNow(m, state) == 1)
            {
                active = kNone;
                return;
            }
            Vector place;
            if (state.followed)
                place = PlaceOf(m, state, *m.Use(state.followed));
            else
            {
                ScriptObject* player = FirstPlayer(m, state);
                ScriptObject* body = player ? Field<ScriptObject*>(m, *player, u"Pawn") : nullptr;
                if (!body)
                    return;
                place = Field<Vector>(m, *m.Use(body), u"Location");
            }
            const int32_t which = AreaAround(m, areas, place, false);
            if (which < 0)
                return;
            const Members area = areas.InList(u"Infos", which);
            if (!area.Get<bool>(u"bIsExplored") && area.Get<ScriptObject*>(u"Map")) // 82ACF2A0
                AddMap(m, state, maps, area.Get<ScriptObject*>(u"Map"), false, false);
            const MapNumber number = area.Get<MapNumber>(u"VolumeID");
            if (number != active)
                TellListener(m, maps, u"__OnMapVolumeTouched__Delegate", 2, [&](const ScriptFunction& f, std::byte* values) {
                    std::memcpy(values + f.parameters[0]->offset, &number, sizeof(number));
                    *reinterpret_cast<ScriptObject**>(values + f.parameters[1]->offset) = AreaNumbered(m, areas, number);
                });
            active = number;
        }

        void RemoveQuickly(const ObjectVariable& element, ScriptArray& list, int32_t i) // the last one takes its place
        {
            if (i != list.count - 1)
                CopyValue(element, list.data + size_t(i) * element.element_size, list.data + size_t(list.count - 1) * element.element_size);
            RemoveFromArray(element, list, list.count - 1, 1);
        }
    }

    namespace
    {
        void Register(const Members& all, ScriptObject& one) // once
        {
            ScriptArray& known = all.Get<ScriptArray>(u"Registered");
            for (int32_t i = 0; i < known.count; i++)
                if (At(known, i) == &one)
                    return;
            InsertInArray(all.ElementOf(u"Registered"), known, known.count, 1);
            reinterpret_cast<ScriptObject**>(known.data)[known.count - 1] = &one;
        }
        void WithoutNothing(const Members& all) // 824ACC50
        {
            ScriptArray& known = all.Get<ScriptArray>(u"Registered");
            for (int32_t i = known.count; i-- > 0;)
                if (!At(known, i))
                    RemoveFromArray(all.ElementOf(u"Registered"), known, i, 1);
        }

        // 82ACF700: the areas on the maps that the player has. One that is drawn for an area shows that the player knows it.
        void FindOnMap(ScriptMachine& m, const Members& map, const Members& areas) // 82ACF5C8
        {
            ScriptArray& on_it = map.Get<ScriptArray>(u"Volumes");
            const ScriptArray& names = map.Get<ScriptArray>(u"Boundaries");
            for (int32_t k = 0; k < areas.Get<ScriptArray>(u"Infos").count; k++)
            {
                const Members area = areas.InList(u"Infos", k);
                ScriptObject* const drawn = area.Get<ScriptObject*>(u"Map");
                const bool own = CompareText(drawn ? PathOf(m, drawn) : u"None", map.Get<std::u16string>(u"PathName")) == 0;
                const auto *name = reinterpret_cast<const ScriptName*>(names.data), *end = name + names.count;
                if (!own && std::find(name, end, area.Get<ScriptName>(u"MapBoundaries")) == end)
                    continue;
                const MapNumber& number = area.Get<MapNumber>(u"VolumeID");
                if (const auto* all = reinterpret_cast<const MapNumber*>(on_it.data); std::find(all, all + on_it.count, number) == all + on_it.count) // 823FD4E0
                {
                    InsertInArray(map.ElementOf(u"Volumes"), on_it, on_it.count, 1);
                    reinterpret_cast<MapNumber*>(on_it.data)[on_it.count - 1] = number;
                }
                if (own)
                    area.Get<bool>(u"bIsExplored") = true;
            }
        }
        void FindOnMaps(ScriptMachine& m, ScriptObject& maps, const Members& areas)
        {
            const ScriptArray& collected = Field<ScriptArray>(m, maps, u"CollectedMaps");
            for (int32_t i = 0; i < collected.count; i++)
                FindOnMap(m, InList(m, maps, u"CollectedMaps", collected, i), areas);
        }

        // 82ACEB30: the film of a map has a list of the areas that are drawn on it
        void ReadBoundaries(ScriptMachine& m, EngineState& state, const Members& entry, ScriptObject& map)
        {
            ScriptObject& player = *m.MakeObject(m.Program().Find(u"SHGame.SHMovie"), state.transient, {}, nullptr);
            Field<ScriptObject*>(m, player, u"MovieInfo") = &map;
            StartMovie(m, state, player, false);
            ShowFilm(m, state, player, false);
            AdvanceFilm(m, state, player, 0.0f);
            if (const std::shared_ptr<InterfaceFilm> film = FilmsOf(state).Of(&player))
            {
                Flash::Playback& plays = PlaybackOf(m, state, film);
                Flash::Machine& scripts = plays.Scripts();
                const Flash::Value areas = plays.GetVariable(u"_root._boundProvider");
                ScriptArray& names = entry.Get<ScriptArray>(u"Boundaries");
                if (areas.AsObject())
                    ThingInFilm(m, *film, areas, {}); // the original reads the list by way of the objects that scripts get, which go with the film
                for (int32_t i = 0; areas.AsObject(); i++)
                {
                    const Flash::Value area = scripts.Get(areas, Flash::Machine::NumberText(i));
                    if (!area.AsObject())
                        break;
                    ThingInFilm(m, *film, area, {});
                    const Flash::Value name = scripts.Get(area, u"name");
                    if (!name.IsText() || name.text->empty())
                        continue;
                    const ScriptName one = m.NameFrom(*name.text);
                    if (const auto* all = reinterpret_cast<const ScriptName*>(names.data); std::find(all, all + names.count, one) != all + names.count)
                        continue;
                    InsertInArray(entry.ElementOf(u"Boundaries"), names, names.count, 1);
                    reinterpret_cast<ScriptName*>(names.data)[names.count - 1] = one;
                }
            }
            CloseMovie(m, state, player, true);
        }

        uint32_t Checksum(const MapNumber& number) // 8230C858: of its bytes, as the console has them
        {
            uint32_t sum = ~0u;
            for (const int32_t word : number)
                for (int32_t shift = 24; shift >= 0; shift -= 8)
                {
                    sum ^= (uint32_t(word) >> shift & 255) << 24;
                    for (int32_t bit = 0; bit < 8; bit++)
                        sum = sum << 1 ^ (sum & 0x80000000u ? 0x04C11DB7u : 0);
                }
            return ~sum;
        }

        // 82ACC028: a mark as the film of a map draws it
        std::u16string TextOfMark(ScriptMachine& m, const Members& area, const Members& mark)
        {
            const auto real = [](float v) {
                char text[64];
                return std::u16string(text, text + std::snprintf(text, sizeof(text), "%f", double(v)));
            };
            const Members box = area.Inside(u"Boundaries");
            const Vector &least = box.Get<Vector>(u"Min"), &most = box.Get<Vector>(u"Max"), &at = mark.Get<Vector>(u"Location");
            const float turn = area.Get<float>(u"DirectionOffset"), size = area.Get<float>(u"IconScale") * 0.01f;
            float x = (at.x - least.x) / (most.x - least.x), y = (at.y - least.y) / (most.y - least.y);
            if (constexpr float kNothing = 1e-8f; std::fabs(turn) < kNothing)
                x = std::exchange(y, 1.0f - x);
            const MapNumber& number = mark.Get<MapNumber>(u"ComponentID");
            char hex[40];
            std::snprintf(hex, sizeof(hex), "%08X%08X%08X%08X", uint32_t(number[0]), uint32_t(number[1]), uint32_t(number[2]), uint32_t(number[3]));
            ScriptObject* const picture = mark.Get<ScriptObject*>(u"Resource");
            const std::u16string path = PathOf(m, picture);
            const Members scale = mark.Inside(u"Scale");

            std::u16string out;
            Say(out, u"name", path.substr(path.find_last_of(u'.') + 1) + u"_" + std::u16string(hex, hex + 32));
            Say(out, u"ident", Native::Number(int32_t(Checksum(number))));
            Say(out, u"bounds", InSmallLetters(m.World().Names().Text(area.Get<ScriptName>(u"MapBoundaries"))));
            Say(out, u"visible", true);
            Say(out, u"image", AddressOf(m, picture));
            Say(out, u"x", real(x));
            Say(out, u"y", real(y));
            Say(out, u"zorder", Native::Number(mark.Get<uint8_t>(u"ZOrder")));
            Say(out, u"rotation", real(mark.Get<float>(u"Rotation") + turn));
            Say(out, u"xscale", real(scale.Get<float>(u"X") * size));
            Say(out, u"yscale", real(scale.Get<float>(u"Y") * size));
            Say(out, u"alpha", real(100.0f)); // the original always takes white here, whatever the mark's own colour
            Say(out, u"color", Native::Number(0xFFFFFF));
            return out;
        }

        // 82ACCDB0: what is in an area, with the highest first
        void SayMarks(ScriptMachine& m, EngineState& state, const Members& marks, const Members& area, std::vector<std::u16string>& out)
        {
            const auto mark = [&](int32_t i) { return marks.InList(u"Infos", i); };
            std::vector<int32_t> shown;
            if (const auto contents = state.map_contents.find(area.Get<MapNumber>(u"VolumeID")); contents != state.map_contents.end())
                for (const auto& [number, visible] : contents->second)
                    if (const int32_t i = visible ? Find(marks, number) : -1; i >= 0 && mark(i).Get<ScriptObject*>(u"Resource"))
                        shown.push_back(i);
            std::ranges::stable_sort(shown, std::ranges::greater(), [&](int32_t i) { return mark(i).Get<uint8_t>(u"ZOrder"); });
            for (const int32_t i : shown)
                out.push_back(TextOfMark(m, area, mark(i)));
        }

        void EnterArea(ScriptMachine& m, EngineState& state, ScriptObject& maps, ScriptObject& area) // 82ACFB80
        {
            if (!state.playing)
                return;
            if (!Field<ScriptObject*>(m, area, u"Map"))
                return m.Warn("an area of the map without a map");
            const MapNumber number = Field<MapNumber>(m, area, u"VolumeID");
            if (number == kNone)
                return m.Warn("an area of the map without a number");
            if (!Field<ScriptObject*>(m, area, u"BrushComponent"))
                return;
            const Members areas = Inside(m, maps, u"Volumes");
            Register(areas, area);
            ScriptArray& entries = areas.Get<ScriptArray>(u"Infos");
            int32_t i = 0;
            while (i < entries.count && areas.InList(u"Infos", i).Get<MapNumber>(u"VolumeID") != number)
                i++;
            const bool is_new = i == entries.count;
            if (is_new)
            {
                InsertInArray(areas.ElementOf(u"Infos"), entries, i, 1);
                areas.InList(u"Infos", i).Get<MapNumber>(u"VolumeID") = number;
            }
            // For a new one the original asks its list here whether the player gets the map with it (ExploreType 2), which that does not know yet: never.
            DescribeArea(m, areas.InList(u"Infos", i), area);
            FindOnMaps(m, maps, areas);
            if (is_new)
                TellListener(m, maps, u"__OnMapVolumeRegistered__Delegate", 1, [&](const ScriptFunction& f, std::byte* values) { *reinterpret_cast<ScriptObject**>(values + f.parameters[0]->offset) = &area; });
            areas.InList(u"Infos", i).Get<bool>(u"bIsLoaded") = true;
            areas.Get<bool>(u"bDirty") = true;
        }

        void EnterMark(ScriptMachine& m, EngineState& state, ScriptObject& maps, ScriptObject& mark) // 82AD0528
        {
            if (!state.playing)
                return;
            const MapNumber number = Field<MapNumber>(m, mark, u"ComponentID");
            if (number == kNone)
                return m.Warn("a mark on the map without a number");
            const Members marks = Inside(m, maps, u"Components");
            ScriptArray& entries = marks.Get<ScriptArray>(u"Infos");
            Register(marks, mark);
            int32_t i = Find(marks, number);
            const bool is_new = i < 0;
            if (is_new)
            {
                i = entries.count;
                InsertInArray(marks.ElementOf(u"Infos"), entries, i, 1);
                marks.InList(u"Infos", i).Get<MapNumber>(u"ComponentID") = number;
            }
            const Members entry = marks.InList(u"Infos", i);
            if (!is_new)
                Field<bool>(m, mark, u"bIsExplored") = entry.Get<bool>(u"bExplored"), Field<bool>(m, mark, u"bIsHidden") = entry.Get<bool>(u"bHidden");
            Describe(m, state, entry, mark);
            if (is_new)
                marks.Get<bool>(u"bDirty") = true;
        }
    }

    // 82ACDCA8, 82ACDD58
    void EnterMap(ScriptMachine& m, EngineState& state, ScriptObject& mark)
    {
        if (!IsUsed(m, state, mark))
            return;
        MapNumber& number = Field<MapNumber>(m, mark, u"ComponentID");
        if (number == kNone && !(state.playing && Field<bool>(m, mark, u"bNeedsSave")))
            number = state.new_number ? state.new_number() : NewNumber();
        ScriptObject* maps = Maps(m, state);
        if (maps)
            EnterMark(m, state, *maps, mark);
    }

    void LoadMaps(ScriptMachine& m, EngineState& state, ScriptObject& maps, ScriptObject& data)
    {
        const auto named = [&](const std::u16string& path, const char16_t* cls) -> ScriptObject* { // 82ADB4F0, 82ADB938: they load what is not there
            ScriptObject* const there = path.empty() ? nullptr : m.Use(FindObject(m, path, nullptr, false));
            if (!there && !path.empty())
                throw NotWritten("loading a picture for the map");
            return there && Is(m, *there, cls) ? there : nullptr;
        };
        using Two = std::array<float, 2>;
        using Colour = std::array<uint8_t, 4>;
        const Members areas = Inside(m, maps, u"Volumes"), marks = Inside(m, maps, u"Components");

        ScriptArray& collected = Field<ScriptArray>(m, maps, u"CollectedMaps");
        const ScriptArray& saved = Field<ScriptArray>(m, data, u"Maps");
        const int32_t first = Field<int32_t>(m, maps, u"FisrtTransientMapIndex");
        if (first < 0 || first > collected.count)
            throw ScriptError("maps of the player before the first");
        ResizeArray(ElementOf(m, maps, u"CollectedMaps"), collected, first), ResizeArray(ElementOf(m, maps, u"CollectedMaps"), collected, first + saved.count);
        for (int32_t i = 0; i < saved.count; i++)
        {
            const Members from = InList(m, data, u"Maps", saved, i), to = InList(m, maps, u"CollectedMaps", collected, first + i);
            CopyValue(VariableOf(m, to.Type(), u"Volumes"), reinterpret_cast<std::byte*>(&to.Get<ScriptArray>(u"Volumes")), reinterpret_cast<const std::byte*>(&from.Get<ScriptArray>(u"Volumes")));
            to.Get<std::u16string>(u"Resource") = from.Get<std::u16string>(u"Resource"), to.Get<std::u16string>(u"PathName") = from.Get<std::u16string>(u"PathName");
            to.Get<int32_t>(u"UpMap") = to.Get<int32_t>(u"DownMap") = -1;
            const ScriptArray& texts = from.Get<ScriptArray>(u"Boundaries");
            ScriptArray& names = to.Get<ScriptArray>(u"Boundaries");
            ResizeArray(to.ElementOf(u"Boundaries"), names, texts.count);
            for (int32_t k = 0; k < texts.count; k++)
                reinterpret_cast<ScriptName*>(names.data)[k] = m.NameFrom(reinterpret_cast<const std::u16string*>(texts.data)[k]);
        }

        const ScriptArray& places = Field<ScriptArray>(m, data, u"Volumes");
        ScriptArray& entries = areas.Get<ScriptArray>(u"Infos");
        ResizeArray(areas.ElementOf(u"Infos"), entries, 0), ResizeArray(areas.ElementOf(u"Infos"), entries, places.count);
        state.map_contents.clear();
        for (int32_t i = 0; i < places.count; i++)
        {
            const Members from = InList(m, data, u"Volumes", places, i), to = areas.InList(u"Infos", i), box = to.Inside(u"Boundaries"), old = from.Inside(u"Boundaries");
            const MapNumber& number = to.Get<MapNumber>(u"VolumeID") = from.Get<MapNumber>(u"VolumeID");
            to.Get<bool>(u"bIsLoaded") = AreaNumbered(m, areas, number) != nullptr;
            box.Get<Vector>(u"Min") = old.Get<Vector>(u"Min"), box.Get<Vector>(u"Max") = old.Get<Vector>(u"Max"), box.Get<uint8_t>(u"IsValid") = old.Get<uint8_t>(u"IsValid");
            to.Get<ScriptObject*>(u"Map") = named(from.Get<std::u16string>(u"MapResource"), u"GFxUI.SwfMovie"), to.Get<uint8_t>(u"MapType") = uint8_t(from.Get<int32_t>(u"MapType"));
            to.Get<ScriptName>(u"MapBoundaries") = m.NameFrom(from.Get<std::u16string>(u"MapBoundaries")), to.Get<uint8_t>(u"ExploreType") = uint8_t(from.Get<int32_t>(u"ExploreType"));
            for (const char16_t* one : { u"IconScale", u"DirectionOffset" })
                to.Get<float>(one) = from.Get<float>(one);
            auto& contents = state.map_contents[number];
            const ScriptArray& inside = from.Get<ScriptArray>(u"Components");
            for (int32_t k = 0; k < inside.count; k++)
                if (const MapNumber& mark = reinterpret_cast<const MapNumber*>(inside.data)[k]; std::ranges::none_of(contents, [&](const auto& one) { return one.first == mark; }))
                    contents.push_back({ mark, 1 });
        }
        WithoutNothing(areas);
        for (int32_t i = 0; i < areas.Get<ScriptArray>(u"Registered").count; i++)
            EnterArea(m, state, maps, *m.Use(At(areas.Get<ScriptArray>(u"Registered"), i)));

        const ScriptArray& signs = Field<ScriptArray>(m, data, u"Components");
        ScriptArray& infos = marks.Get<ScriptArray>(u"Infos");
        ResizeArray(marks.ElementOf(u"Infos"), infos, 0), ResizeArray(marks.ElementOf(u"Infos"), infos, signs.count);
        for (int32_t i = 0; i < signs.count; i++)
        {
            const Members from = InList(m, data, u"Components", signs, i), to = marks.InList(u"Infos", i);
            to.Get<MapNumber>(u"ComponentID") = from.Get<MapNumber>(u"ComponentID"), to.Get<uint8_t>(u"DisplayIn") = uint8_t(from.Get<int32_t>(u"DisplayIn"));
            to.Get<Vector>(u"Location") = from.Get<Vector>(u"Location"), to.Get<ScriptObject*>(u"Resource") = named(from.Get<std::u16string>(u"Resource"), u"Core.Object");
            to.Get<Two>(u"Scale") = from.Get<Two>(u"Scale"), to.Get<uint8_t>(u"ZOrder") = from.Get<uint8_t>(u"ZOrder");
            to.Get<float>(u"Rotation") = from.Get<float>(u"Rotation"), to.Get<Colour>(u"Color") = from.Get<Colour>(u"Color");
            to.Get<bool>(u"bExplored") = from.Get<bool>(u"bExplored"), to.Get<bool>(u"bHidden") = from.Get<bool>(u"bHidden"), to.Get<bool>(u"bNeedsSave") = true;
        }
        WithoutNothing(marks);
        for (int32_t i = 0; i < marks.Get<ScriptArray>(u"Registered").count; i++)
            EnterMark(m, state, maps, *m.Use(At(marks.Get<ScriptArray>(u"Registered"), i)));
        Field<bool>(m, maps, u"bForceUpdate") = true;
    }

    void EnterMapArea(ScriptMachine& m, EngineState& state, ScriptObject& area)
    {
        ScriptObject* const maps = IsInTemplate(m, &area) ? nullptr : m.Use(Maps(m, state));
        if (!maps)
            return;
        if (Field<MapNumber>(m, area, u"VolumeID") == kNone)
            return m.Warn("an area of the map without a number");
        EnterArea(m, state, *maps, area);
    }

    // 82ACDED0, 82AD06C8
    void LeaveMapArea(ScriptMachine& m, EngineState& state, ScriptObject& area)
    {
        const MapNumber number = Field<MapNumber>(m, area, u"VolumeID");
        ScriptObject* const maps = IsInTemplate(m, &area) || number == kNone ? nullptr : m.Use(Maps(m, state));
        if (!maps)
            return;
        const Members areas = Inside(m, *maps, u"Volumes"); // 82ACFE18
        ScriptArray& known = areas.Get<ScriptArray>(u"Registered");
        for (int32_t i = 0; i < known.count; i++)
            if (At(known, i) == &area)
            {
                RemoveQuickly(areas.ElementOf(u"Registered"), known, i);
                break;
            }
        const ScriptArray& entries = areas.Get<ScriptArray>(u"Infos");
        int32_t i = 0;
        while (i < entries.count && areas.InList(u"Infos", i).Get<MapNumber>(u"VolumeID") != number)
            i++;
        if (i == entries.count)
            return m.Warn("an area that the map does not know");
        areas.InList(u"Infos", i).Get<bool>(u"bIsLoaded") = false;
        if (MapNumber& active = areas.Get<MapNumber>(u"ActiveVolumeID"); active == number)
            active = kNone;
        FindOnMaps(m, *maps, areas);
        TellListener(m, *maps, u"__OnMapVolumeUnregistered__Delegate", 1, [&](const ScriptFunction& f, std::byte* values) { *reinterpret_cast<ScriptObject**>(values + f.parameters[0]->offset) = &area; });
        areas.Get<bool>(u"bDirty") = true;
    }

    void LeaveMap(ScriptMachine& m, EngineState& state, ScriptObject& mark)
    {
        ScriptObject* maps = IsUsed(m, state, mark) ? Maps(m, state) : nullptr;
        if (maps && state.followed == &mark)
            state.followed = nullptr;
        const MapNumber number = Field<MapNumber>(m, mark, u"ComponentID");
        if (!maps || number == kNone)
            return;
        const Members marks = Inside(m, *maps, u"Components");
        ScriptArray &known = marks.Get<ScriptArray>(u"Registered"), &entries = marks.Get<ScriptArray>(u"Infos");
        for (int32_t i = 0; i < known.count; i++)
            if (At(known, i) == &mark)
            {
                RemoveQuickly(marks.ElementOf(u"Registered"), known, i);
                break;
            }
        if (const int32_t i = Find(marks, number); i < 0)
            m.Warn("a mark that the map does not know");
        else if (IsSaved(m, mark))
            Describe(m, state, marks.InList(u"Infos", i), mark);
        else
            RemoveQuickly(marks.ElementOf(u"Infos"), entries, i);
        for (int32_t i = known.count; i-- > 0;) // 82AD0418
            if (!At(known, i))
                RemoveQuickly(marks.ElementOf(u"Registered"), known, i);
        Field<bool>(m, *maps, u"bForceUpdate") = true;
        marks.Get<bool>(u"bDirty") = true;
    }

    void SaveMaps(ScriptMachine& m, EngineState& state, ScriptObject& maps, ScriptObject& data)
    {
        const auto path = [&](ScriptObject* what) { return what ? PathOf(m, what) : std::u16string(); };
        const auto name = [&](ScriptName what) { return m.World().Names().Text(what); };
        const auto list = [&](const char16_t* which) -> ScriptArray& { return Field<ScriptArray>(m, data, which); };
        using Two = std::array<float, 2>;
        using Colour = std::array<uint8_t, 4>;

        const ScriptArray& collected = Field<ScriptArray>(m, maps, u"CollectedMaps");
        const int32_t first = Field<int32_t>(m, maps, u"FisrtTransientMapIndex");
        if (first < 0)
            throw ScriptError("maps of the player before the first");
        ResizeArray(ElementOf(m, data, u"Maps"), list(u"Maps"), 0);
        ResizeArray(ElementOf(m, data, u"Maps"), list(u"Maps"), std::max(collected.count - first, 0));

        const Members marks = Inside(m, maps, u"Components"), areas = Inside(m, maps, u"Volumes");
        for (int32_t i = 0; i < marks.Get<ScriptArray>(u"Infos").count; i++)
        {
            const Members entry = marks.InList(u"Infos", i);
            ScriptObject* const mark = MarkNumbered(m, marks, entry.Get<MapNumber>(u"ComponentID"));
            if (!(mark ? IsSaved(m, *mark) : entry.Get<bool>(u"bNeedsSave")))
                continue;
            ScriptArray& all = list(u"Components");
            ResizeArray(ElementOf(m, data, u"Components"), all, all.count + 1);
            const Members to = InList(m, data, u"Components", all, all.count - 1);
            to.Get<MapNumber>(u"ComponentID") = entry.Get<MapNumber>(u"ComponentID"), to.Get<int32_t>(u"DisplayIn") = entry.Get<uint8_t>(u"DisplayIn");
            to.Get<Vector>(u"Location") = entry.Get<Vector>(u"Location"), to.Get<std::u16string>(u"Resource") = path(entry.Get<ScriptObject*>(u"Resource"));
            to.Get<Two>(u"Scale") = entry.Get<Two>(u"Scale"), to.Get<uint8_t>(u"ZOrder") = entry.Get<uint8_t>(u"ZOrder");
            to.Get<float>(u"Rotation") = entry.Get<float>(u"Rotation"), to.Get<Colour>(u"Color") = entry.Get<Colour>(u"Color");
            to.Get<bool>(u"bExplored") = entry.Get<bool>(u"bExplored"), to.Get<bool>(u"bHidden") = entry.Get<bool>(u"bHidden");
        }

        for (int32_t i = 0; i < areas.Get<ScriptArray>(u"Infos").count; i++)
        {
            const Members entry = areas.InList(u"Infos", i);
            if (!entry.Get<bool>(u"bIsExplored"))
                continue;
            ScriptArray& all = list(u"Volumes");
            ResizeArray(ElementOf(m, data, u"Volumes"), all, all.count + 1);
            const Members to = InList(m, data, u"Volumes", all, all.count - 1), box = to.Inside(u"Boundaries"), from = entry.Inside(u"Boundaries");
            const MapNumber& number = to.Get<MapNumber>(u"VolumeID") = entry.Get<MapNumber>(u"VolumeID");
            box.Get<Vector>(u"Min") = from.Get<Vector>(u"Min"), box.Get<Vector>(u"Max") = from.Get<Vector>(u"Max"), box.Get<uint8_t>(u"IsValid") = from.Get<uint8_t>(u"IsValid");
            to.Get<std::u16string>(u"MapResource") = path(entry.Get<ScriptObject*>(u"Map")), to.Get<int32_t>(u"MapType") = entry.Get<uint8_t>(u"MapType");
            to.Get<std::u16string>(u"MapBoundaries") = name(entry.Get<ScriptName>(u"MapBoundaries")), to.Get<int32_t>(u"ExploreType") = entry.Get<uint8_t>(u"ExploreType");
            for (const char16_t* one : { u"IconScale", u"DirectionOffset" })
                to.Get<float>(one) = entry.Get<float>(one);
            ScriptArray& inside = to.Get<ScriptArray>(u"Components");
            if (const auto contents = state.map_contents.find(number); contents != state.map_contents.end())
                for (const auto& [mark, shown] : contents->second)
                    if (shown == 1)
                    {
                        ResizeArray(to.ElementOf(u"Components"), inside, inside.count + 1);
                        reinterpret_cast<MapNumber*>(inside.data)[inside.count - 1] = mark;
                    }
        }

        for (int32_t i = first; i < collected.count; i++)
        {
            const Members entry = InList(m, maps, u"CollectedMaps", collected, i), to = InList(m, data, u"Maps", list(u"Maps"), i - first);
            CopyValue(VariableOf(m, to.Type(), u"Volumes"), reinterpret_cast<std::byte*>(&to.Get<ScriptArray>(u"Volumes")), reinterpret_cast<const std::byte*>(&entry.Get<ScriptArray>(u"Volumes")));
            to.Get<std::u16string>(u"Resource") = entry.Get<std::u16string>(u"Resource"), to.Get<std::u16string>(u"PathName") = entry.Get<std::u16string>(u"PathName");
            const ScriptArray& names = entry.Get<ScriptArray>(u"Boundaries");
            ScriptArray& texts = to.Get<ScriptArray>(u"Boundaries");
            ResizeArray(to.ElementOf(u"Boundaries"), texts, names.count);
            for (int32_t k = 0; k < names.count; k++)
                reinterpret_cast<std::u16string*>(texts.data)[k] = name(reinterpret_cast<const ScriptName*>(names.data)[k]);
        }
    }

    void AddMap(ScriptMachine& m, EngineState& state, ScriptObject& maps, ScriptObject* map, bool notify, bool open)
    {
        if (!m.Use(map))
            return;
        ScriptArray& all = Field<ScriptArray>(m, maps, u"CollectedMaps");
        const auto entry = [&](int32_t i) { return InList(m, maps, u"CollectedMaps", all, i); };
        const std::u16string path = Folded(PathOf(m, map));
        bool there = false; // 82ACF4E0
        for (int32_t i = 0; i < all.count && !there; i++)
            there = Folded(entry(i).Get<std::u16string>(u"PathName")) == path;
        if (!there)
        {
            InsertInArray(ElementOf(m, maps, u"CollectedMaps"), all, all.count, 1);
            const Members one = entry(all.count - 1);
            one.Get<std::u16string>(u"Resource") = AddressOf(m, map), one.Get<std::u16string>(u"PathName") = path;
            one.Get<int32_t>(u"UpMap") = one.Get<int32_t>(u"DownMap") = -1;
            ReadBoundaries(m, state, one, *map);
            FindOnMap(m, one, Inside(m, maps, u"Volumes"));
            TellListener(m, maps, u"__OnNewMapCollected__Delegate", 2, [&](const ScriptFunction& f, std::byte* values) {
                CopyValue(*f.parameters[0], values + f.parameters[0]->offset, one.Data());
                *reinterpret_cast<bool*>(values + f.parameters[1]->offset) = notify;
            });
            CountOne(m, state, u"diary.collected.maps");
        }
        if (open)
            m.Event(maps, u"OpenDiary", FirstPlayer(m, state));
        Field<bool>(m, maps, u"bForceUpdate") = true;
    }

    ScriptObject* FilmByName(ScriptMachine& m, EngineState& state, const std::u16string& path)
    {
        ScriptObject* const there = m.World().Find(path);
        const size_t end = path.find(u'.');
        if (there || end == std::u16string::npos || !state.load_package_now)
            return As(m, there, u"GFxUI.SwfMovie");
        std::u16string package = path.substr(0, end);
        if (state.has_package && !state.has_package(package))
            package += u"_SF"; // as it is on the disc
        if (!state.has_package || state.has_package(package))
            state.load_package_now(package);
        return As(m, m.World().Find(path), u"GFxUI.SwfMovie");
    }

    std::vector<std::u16string> TextsOfMap(ScriptMachine& m, EngineState& state, ScriptObject& content, ScriptObject& maps, int32_t which)
    {
        const Members areas = Inside(m, maps, u"Volumes"), map = InList(m, maps, u"CollectedMaps", Field<ScriptArray>(m, maps, u"CollectedMaps"), which);
        const std::u16string& address = map.Get<std::u16string>(u"Resource");
        if (address.empty())
            return {};
        const ScriptArray& on_it = map.Get<ScriptArray>(u"Volumes");
        const auto area = [&](const MapNumber& number) { // 82ACF958
            int32_t i = 0;
            while (i < areas.Get<ScriptArray>(u"Infos").count && areas.InList(u"Infos", i).Get<MapNumber>(u"VolumeID") != number)
                i++;
            return i < areas.Get<ScriptArray>(u"Infos").count ? i : -1;
        };
        std::vector<int32_t> drawn;
        for (int32_t i = 0; i < on_it.count; i++)
            if (const int32_t k = area(reinterpret_cast<const MapNumber*>(on_it.data)[i]); k >= 0)
                drawn.push_back(k);

        std::u16string bounds = u"default";
        for (const int32_t k : drawn)
            if (areas.InList(u"Infos", k).Get<MapNumber>(u"VolumeID") == areas.Get<MapNumber>(u"ActiveVolumeID"))
            {
                if (const ScriptName name = areas.InList(u"Infos", k).Get<ScriptName>(u"MapBoundaries"); name != ScriptName{})
                    bounds = InSmallLetters(m.World().Names().Text(name));
                break;
            }

        const std::u16string path = Replaced(address.substr(address.find(u"://") == std::u16string::npos ? 0 : address.find(u"://") + 3), u"/", u"."); // 82A35CB8
        if (ScriptObject* const film = FilmByName(m, state, path)) // the last ones are kept, as the page's film looks for them
        {
            constexpr int32_t kKept = 5;
            ScriptArray& cache = Field<ScriptArray>(m, content, u"Cache");
            bool known = false;
            for (int32_t i = 0; i < cache.count && !known; i++)
                known = At(cache, i) == film;
            if (!known)
                Append(m, content, u"Cache", film);
            if (!known && cache.count > kKept)
                RemoveFromArray(ElementOf(m, content, u"Cache"), cache, 0, 1);
        }

        std::vector<std::u16string> out(1);
        Say(out[0], u"source", address);
        Say(out[0], u"bounds", bounds);
        if (WorldNow(m, state) != 1) // the other world shows no marks
            for (const int32_t k : drawn)
                SayMarks(m, state, Inside(m, maps, u"Components"), areas.InList(u"Infos", k), out);
        return out;
    }

    void SortMaps(ScriptMachine& m, ScriptObject& maps)
    {
        const SettingsSection* const section = m.World().Settings() ? m.World().Settings()->Find(SettingsFiles::FileFor(u"Game"), u"SHMap") : nullptr;
        const std::vector<const std::u16string*> wanted = section ? section->List(u"PriorityList") : std::vector<const std::u16string*>{};
        ScriptArray& all = Field<ScriptArray>(m, maps, u"CollectedMaps");
        const ObjectVariable& element = ElementOf(m, maps, u"CollectedMaps");
        const int32_t first = std::max(Field<int32_t>(m, maps, u"FisrtTransientMapIndex"), 0);
        std::vector<int32_t> order(wanted.size(), -1); // the later of two with one name counts
        for (int32_t i = first; i < all.count; i++)
        {
            const std::u16string path = Folded(InList(m, maps, u"CollectedMaps", all, i).Get<std::u16string>(u"PathName"));
            const auto place = std::ranges::find_if(wanted, [&](const std::u16string* one) { return Folded(*one) == path; });
            if (place != wanted.end())
                order[size_t(place - wanted.begin())] = i;
            else
                order.push_back(i);
        }
        std::erase(order, -1);
        ScriptArray sorted;
        ResizeArray(element, sorted, std::min(first, all.count) + int32_t(order.size()));
        for (int32_t i = 0; i < sorted.count; i++)
            CopyValue(element, sorted.data + size_t(i) * element.element_size, all.data + size_t(i < first ? i : order[size_t(i - first)]) * element.element_size);
        std::swap(all, sorted);
        DestroyValue(VariableOf(m, *maps.type, u"CollectedMaps"), reinterpret_cast<std::byte*>(&sorted));
    }

    int32_t MapAroundPlayer(ScriptMachine& m, ScriptObject& maps)
    {
        const Members areas = Inside(m, maps, u"Volumes");
        const ScriptArray& all = Field<ScriptArray>(m, maps, u"CollectedMaps");
        for (int32_t i = 0; i < areas.Get<ScriptArray>(u"Infos").count; i++)
        {
            const Members area = areas.InList(u"Infos", i);
            if (area.Get<MapNumber>(u"VolumeID") != areas.Get<MapNumber>(u"ActiveVolumeID"))
                continue;
            ScriptObject* const drawn = area.Get<ScriptObject*>(u"Map");
            const std::u16string path = drawn ? Folded(PathOf(m, drawn)) : std::u16string();
            for (int32_t k = 0; k < all.count && !path.empty(); k++)
            {
                const std::u16string& address = InList(m, maps, u"CollectedMaps", all, k).Get<std::u16string>(u"Resource");
                const size_t from = address.find(u"://");
                if (Folded(Replaced(from == std::u16string::npos ? address : address.substr(from + 3), u"/", u".")) == path)
                    return k;
            }
            break;
        }
        return 0;
    }

    void RegisterMap(ScriptMachine& machine, EngineState& state)
    {
        machine.Register(u"SHGame.SHMapWorker.Tick", [&state](NativeCall& call) { // 82ACED60
            ScriptMachine& m = call.machine;
            ScriptObject& maps = *call.self;
            const float& delay = Field<float>(m, maps, u"UpdateDelay");
            float& time = state.map_time ? *state.map_time : state.map_time.emplace(delay);
            bool& now = Field<bool>(m, maps, u"bForceUpdate");
            for (const char16_t* what : { u"Volumes", u"Components" })
                now |= Inside(m, maps, what).Get<bool>(u"bDirty");
            time += call.Get<float>(0);
            if (!now && time < delay)
                return;
            const Members areas = Inside(m, maps, u"Volumes"), marks = Inside(m, maps, u"Components");
            now = areas.Get<bool>(u"bDirty") = marks.Get<bool>(u"bDirty") = false;
            time = 0.0f;
            for (int32_t i = 0; i < marks.Get<ScriptArray>(u"Infos").count; i++) // 82ACF190
            {
                const Members entry = marks.InList(u"Infos", i);
                ScriptObject* mark = MarkNumbered(m, marks, entry.Get<MapNumber>(u"ComponentID"));
                MapNumber& area = entry.Get<MapNumber>(u"BestVolumeID");
                if (!(mark && Describe(m, state, entry, *mark)) && area != kNone)
                    continue;
                const int32_t best = entry.Get<uint8_t>(u"DisplayIn") == 0 ? AreaAround(m, areas, entry.Get<Vector>(u"Location"), true) : -1;
                area = best < 0 ? kNone : areas.InList(u"Infos", best).Get<MapNumber>(u"VolumeID");
            }
            for (int32_t i = 0; i < areas.Get<ScriptArray>(u"Infos").count; i++)
            {
                const Members area = areas.InList(u"Infos", i);
                if (!area.Get<bool>(u"bIsLoaded"))
                    continue;
                if (ScriptObject* there = AreaNumbered(m, areas, area.Get<MapNumber>(u"VolumeID")))
                    DescribeArea(m, area, *there);
                Gather(m, state, areas, marks, area);
            }
            FindPlayer(m, state, maps);
        });
        machine.Register(u"SHGame.SHMapVolume.Register", [&state](NativeCall& call) { EnterMapArea(call.machine, state, *call.self); });     // 82A54198
        machine.Register(u"SHGame.SHMapVolume.Unregister", [&state](NativeCall& call) { LeaveMapArea(call.machine, state, *call.self); }); // 82B59568
        machine.Register(u"SHGame.SHMap.OnMapVolumeTouched", [](NativeCall& call) { // 82ACD6F8: the diary's page turns to the map of that place
            Field<bool>(call.machine, *call.self, u"bNeedDeduceCurrentMap") = Field<bool>(call.machine, *call.self, u"bDirty") = true;
        });
        machine.Register(u"SHGame.SHMapComponent.Follow", [&state](NativeCall& call) { state.followed = call.self; });                 // 82ACE230
        machine.Register(u"SHGame.SHMapComponent.IsTracker", [&state](NativeCall& call) { call.Return(state.followed == call.self); }); // 82ACE208
    }
}
