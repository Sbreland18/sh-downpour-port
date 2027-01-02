#include "level_streaming.h"
#include "level_files.h"

#include "begin_play.h"
#include "character_parts.h"
#include "components.h"
#include "films.h"
#include "game_turn.h"
#include "level_start.h"
#include "loading_game.h"
#include "meetings.h"
#include "newcomers.h"
#include "pickups.h"
#include "player_figure.h"
#include "puzzles.h"
#include "saved_games.h"
#include "scalar_math.h"
#include "sequences.h"
#include "sign_in.h"
#include "solid_bodies.h"
#include "static_cameras.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <limits>
#include <map>
#include <utility>

namespace Native
{
    using namespace Steps;

    namespace
    {
        constexpr double kTurn = 5.0; // milliseconds in a frame that a level may take to enter

        ScriptObject& Needed(ScriptObject* o) { return o ? *o : throw ScriptError("a part of the world without something that it needs"); }
        ScriptObject* Of(ScriptMachine& m, ScriptObject& o, const char16_t* name) { return m.Use(Field<ScriptObject*>(m, o, name)); }

        // Since when it takes its time, as 82762DE0 asks
        class Watch
        {
        public:
            explicit Watch(const EngineState& state) : m_state(state), m_from(Now()) {}
            double Now() const { return m_state.clock ? m_state.clock() : 0.0; }
            double Spent() const { return (Now() - m_from) * 1000.0; }
            bool IsOver() const { return Spent() > kTurn; }
            void Forgive(double seconds) { m_from += seconds; }

        private:
            const EngineState& m_state;
            double m_from;
        };

        bool Lies(ScriptMachine& m, const ScriptObject* what, const ScriptObject& level) { return what && Field<ScriptObject*>(m, *const_cast<ScriptObject*>(what), u"Outer") == &level; }

        // For the loops over a level's actors: what their functions do may add more
        template <typename Do> void EachActor(ScriptMachine& m, Level& level, const Do& act)
        {
            for (size_t i = 0; i < level.actors.size(); i++)
                if (ScriptObject* const actor = m.Use(level.actors[i]))
                    act(*actor);
        }

        void TellPlayers(ScriptMachine& m, EngineState& state, const ScriptObject& level, bool visible)
        {
            const ScriptArray& players = Field<ScriptArray>(m, Needed(state.engine), u"GamePlayers");
            const ScriptName package = m.NameFrom(PackageOf(m, &level));
            for (int32_t i = 0; i < players.count; i++)
                if (ScriptObject* const player = m.Use(At(players, i)))
                    if (ScriptObject* const actor = Of(m, *player, u"Actor"))
                        m.Tell(*actor, u"ServerUpdateLevelVisibility", package, visible);
        }

        // ---- What listens to levels that come and go, in the order in which the engine tells them ----

        void TellOfArrival(ScriptMachine& m, EngineState& state, ScriptObject& level) // event 48
        {
            LevelComes(m, state, level);         // 82C590C0
            state.light_environments_seen = 0;   // 823E3030
        }

        // 82C3B2A8: nothing appears in it any more, and what lies around may have lost its ground
        void ForgetPlaces(ScriptMachine& m, EngineState& state, ScriptObject& pickups, const ScriptObject& level)
        {
            Field<float>(m, pickups, u"m_TimeToGroundCheck") = 0.1f;
            const ScriptArray& parts = Field<ScriptArray>(m, Needed(WorldInfo(state)), u"StreamingLevels");
            ScriptName name{};
            for (int32_t i = parts.count; i-- > 0;)
                if (ScriptObject* const part = m.Use(At(parts, i)); part && Field<ScriptObject*>(m, *part, u"LoadedLevel") == &level)
                {
                    name = Field<ScriptName>(m, *part, u"PackageName");
                    break;
                }
            ScriptArray& gone = Field<ScriptArray>(m, pickups, u"m_RemovedLevels");
            if (const ScriptName* const all = reinterpret_cast<const ScriptName*>(gone.data); std::find(all, all + gone.count, name) == all + gone.count)
            {
                InsertInArray(ElementOf(m, pickups, u"m_RemovedLevels"), gone, gone.count, 1);
                reinterpret_cast<ScriptName*>(gone.data)[gone.count - 1] = name;
            }
            RemoveSwapping(m, pickups, u"m_SpawnRecords", [&](const Members& one) {
                const ScriptObject* const place = one.Get<ScriptObject*>(u"m_Factory");
                return !place || Lies(m, place, level);
            });
        }

        void TellOfLeaving(ScriptMachine& m, EngineState& state, ScriptObject& level) // event 49
        {
            LevelGoes(m, state, level); // 82C590C0
            state.light_environments_seen = 0;
            if (state.touched) // 82B16288
            {
                const ScriptArray& all = Field<ScriptArray>(m, *state.touched, u"m_Actors");
                for (int32_t i = all.count; i-- > 0;)
                    if (ScriptObject& one = Needed(InList(m, *state.touched, u"m_Actors", all, i).Get<ScriptObject*>(u"m_Actor")); Lies(m, &one, level))
                        NeverGlow(m, state, *state.touched, one);
            }
            if (state.pickups)
                ForgetPlaces(m, state, *state.pickups, level);
            if (state.impacts)
                StopFallsIn(m, state, *state.impacts, level); // 82B95610
            if (state.noises) // 82C6AAB0
                RemoveSwapping(m, *state.noises, u"m_Records", [&](const Members& one) {
                    const ScriptObject* const actor = one.Get<ScriptObject*>(u"m_Actor");
                    return !actor || Lies(m, actor, level);
                });
        }

        // ---- The ways of those who walk by themselves, which lead from level to level ----

        // The original has a tree of all marks and the ways between them by place. Nothing here searches in one, but a way knows whether it is in it.
        bool IsInTree(ScriptMachine& m, ScriptObject& way) { return Field<bool>(m, way, u"bAddToNavigationOctree") && Inside(m, way, u"NavOctreeObject").Get<int32_t>(u"Dummy") != 0; }

        void EnterTree(ScriptMachine& m, ScriptObject& way) // 826A7A38
        {
            bool& wanted = Field<bool>(m, way, u"bAddToNavigationOctree");
            ScriptObject *const start = Of(m, way, u"Start"), *const end = m.Use(Inside(m, way, u"End").Get<ScriptObject*>(u"Actor"));
            if (!wanted || !start || !end)
                return;
            ScriptObject *const a = Of(m, *start, u"CylinderComponent"), *const b = Of(m, *end, u"CylinderComponent");
            const Vector from = Field<Vector>(m, *start, u"Location"), to = Field<Vector>(m, *end, u"Location");
            if (!a || !b || from == to || IsInTree(m, way))
                return;
            const float x = to.x - from.x, y = to.y - from.y, z = to.z - from.z;
            if (!(std::sqrt(MulAdd(y, y, MulAdd(x, x, z * z))) > Field<float>(m, *b, u"CollisionRadius") + Field<float>(m, *a, u"CollisionRadius")))
            {
                wanted = false;
                return;
            }
            const ScriptArray& back = Field<ScriptArray>(m, *end, u"PathList");
            for (int32_t i = 0; i < back.count; i++) // one way of the two between two marks is enough
                if (ScriptObject* const other = m.Use(At(back, i)); other && !Field<bool>(m, *other, u"bDisabled") && Inside(m, *other, u"End").Get<ScriptObject*>(u"Actor") == start)
                {
                    if (IsInTree(m, *other))
                        return;
                    break;
                }
            Inside(m, way, u"NavOctreeObject").Get<int32_t>(u"Dummy") = 1;
        }

        // Functions 928 and 932 of each of a level's marks
        void EnterTree(ScriptMachine& m, ScriptObject& point, bool enters)
        {
            int32_t& node = Inside(m, point, u"NavOctreeObject").Inside(u"OctreeNode").Get<int32_t>(u"Dummy");
            node = enters ? int32_t(node || Field<ScriptObject*>(m, point, u"CylinderComponent")) : 0; // its box there is not needed here
            const ScriptArray& ways = Field<ScriptArray>(m, point, u"PathList");
            for (int32_t i = 0; i < ways.count; i++)
                if (ScriptObject* const way = m.Use(At(ways, i)); way && enters)
                    EnterTree(m, *way);
                else if (way && Inside(m, *way, u"NavOctreeObject").Get<int32_t>(u"Dummy") != 0) // 826A85F0
                    Field<bool>(m, *way, u"bAddToNavigationOctree") = false;
        }

        void EachPoint(ScriptMachine& m, const Level& level, const std::function<void(ScriptObject&)>& act)
        {
            for (ScriptObject* point = m.Use(level.marks.first_point); point; point = Of(m, *point, u"nextNavigationPoint"))
                act(*point);
        }

        // Into the world's three lists of marks, or out of them. 82766530, 827665F8
        struct MarkList
        {
            const char16_t *first, *next;
            ScriptObject *Level::Marks::*from, *Level::Marks::*to;
        };
        constexpr MarkList kMarkLists[] = { { u"NavigationPointList", u"nextNavigationPoint", &Level::Marks::first_point, &Level::Marks::last_point },
            { u"CoverList", u"NextCoverLink", &Level::Marks::first_cover, &Level::Marks::last_cover }, { u"PylonList", u"NextPylon", &Level::Marks::first_pylon, &Level::Marks::last_pylon } };

        void EnterMarks(ScriptMachine& m, EngineState& state, const Level& level)
        {
            if (!level.marks.first_point || !level.marks.last_point)
                return;
            EachPoint(m, level, [&](ScriptObject& point) { EnterTree(m, point, true); });
            for (const MarkList& list : kMarkLists)
                if (level.marks.*list.from && level.marks.*list.to)
                {
                    ScriptObject*& first = Field<ScriptObject*>(m, Needed(WorldInfo(state)), list.first);
                    Field<ScriptObject*>(m, *(level.marks.*list.to), list.next) = first;
                    first = level.marks.*list.from;
                }
        }

        void TakeMarks(ScriptMachine& m, EngineState& state, const Level& level)
        {
            if (!level.marks.first_point || !level.marks.last_point)
                return;
            for (const MarkList& list : kMarkLists)
            {
                ScriptObject *const from = level.marks.*list.from, *const to = level.marks.*list.to;
                if (!from || !to)
                    continue;
                ScriptObject*& after = Field<ScriptObject*>(m, *to, list.next);
                if (ScriptObject*& first = Field<ScriptObject*>(m, Needed(WorldInfo(state)), list.first); first == from)
                    first = after;
                else
                    for (const Level& other : state.levels)
                        if (ScriptObject* const last = other.object == level.object ? nullptr : other.marks.*list.to; last && Field<ScriptObject*>(m, *last, list.next) == from)
                        {
                            Field<ScriptObject*>(m, *last, list.next) = after;
                            break;
                        }
                after = nullptr;
            }
        }

        using Number = std::array<int32_t, 4>;
        struct Way // an Engine.Actor.ActorReference
        {
            ScriptObject** to;
            Number number;
        };
        // Function 828 of an actor: its references to actors of other levels, those that are known now or those that are not
        void FindWays(ScriptMachine& m, ScriptObject& actor, bool known, std::vector<Way>& ways)
        {
            const auto add = [&](const Members& reference) {
                const Members guid = reference.Inside(u"Guid");
                const Number number{ guid.Get<int32_t>(u"A"), guid.Get<int32_t>(u"B"), guid.Get<int32_t>(u"C"), guid.Get<int32_t>(u"D") };
                ScriptObject*& to = reference.Get<ScriptObject*>(u"Actor");
                if (number != Number{} && (to != nullptr) == known && std::ranges::none_of(ways, [&](const Way& w) { return w.to == &to; }))
                    ways.push_back({ &to, number });
            };
            if (Is(m, actor, u"Engine.CoverLink") || Is(m, actor, u"Engine.Pylon") || Is(m, actor, u"Engine.Route") || Is(m, actor, u"Engine.CoverGroup")) // 825494B8, 82642990, 826757E8, 8254EA70
                throw NotWritten("cover, or a net of ways, that leads to another level");
            if (!Is(m, actor, u"Engine.NavigationPoint") || !Field<bool>(m, actor, u"bHasCrossLevelPaths")) // 82672ED0
                return;
            const ScriptArray &paths = Field<ScriptArray>(m, actor, u"PathList"), &volumes = Field<ScriptArray>(m, actor, u"Volumes");
            for (int32_t i = 0; i < paths.count; i++)
                add(Inside(m, Needed(m.Use(At(paths, i))), u"End"));
            for (int32_t i = 0; i < volumes.count; i++)
                add(InList(m, actor, u"Volumes", volumes, i));
        }

        // 827626E0. Nets of ways (Engine.Pylon) have references of their own (8262B618), but no level of the game has such a net.
        void ConnectWays(ScriptMachine& m, EngineState& state, const Level& level, bool leaves)
        {
            if ((!level.marks.first_point || !level.marks.last_point) && level.across.empty())
                return;
            for (ScriptObject* one = Of(m, Needed(WorldInfo(state)), u"ControllerList"); one; one = Of(m, *one, u"NextController"))
                if (!IsLeaving(m, *one) && !Field<bool>(m, *one, u"bDeleteMe"))
                    ForgetWays(m, state, *one, *level.object);
            std::vector<Way> ways;
            for (const Level& other : state.levels)
                for (ScriptObject* const actor : other.across)
                    if (actor)
                        FindWays(m, *m.Use(actor), leaves, ways);
            if (leaves)
            {
                for (const Way& way : ways)
                    if (*way.to && Lies(m, m.Use(*way.to), *level.object))
                        *way.to = nullptr;
                TakeMarks(m, state, level);
                return EachPoint(m, level, [&](ScriptObject& point) { EnterTree(m, point, false); });
            }
            std::map<Number, ScriptObject*> marks;
            for (const Level& other : state.levels)
                for (ScriptObject* const actor : other.actors)
                    if (actor && Is(m, *m.Use(actor), u"Engine.NavigationPoint")) // function 832: others have no number
                    {
                        const Members guid = Inside(m, *actor, u"NavGuid");
                        if (const Number number{ guid.Get<int32_t>(u"A"), guid.Get<int32_t>(u"B"), guid.Get<int32_t>(u"C"), guid.Get<int32_t>(u"D") }; number != Number{})
                            marks[number] = actor;
                    }
            for (const Way& way : ways)
                if (const auto it = marks.find(way.number); it != marks.end())
                    *way.to = it->second;
        }

        // ---- Steps of a level that enters ----

        // The first of them: it is one of the world's levels now
        Level& Enter(ScriptMachine& m, EngineState& state, ScriptObject& object, const Vector& moved)
        {
            state.arriving = { &object };
            if (std::ranges::none_of(state.levels, [&](const Level& l) { return l.object == &object; }))
            {
                const auto it = std::ranges::find_if(state.hidden_levels, [&](const Level& l) { return l.object == &object; });
                if (it == state.hidden_levels.end())
                    throw ScriptError("a level to be shown that is not loaded");
                Level level = std::move(*it);
                state.hidden_levels.erase(it);
                state.levels.push_back(std::move(level));
            }
            Level& level = *std::ranges::find_if(state.levels, [&](const Level& l) { return l.object == &object; });
            if (double(std::sqrt(MulAdd(moved.z, moved.z, MulAdd(moved.x, moved.x, moved.y * moved.y)))) > 1e-4)
                throw NotWritten("a part of the world that is somewhere else than it was made for");
            ScriptObject& info = Needed(WorldInfo(state));
            EachActor(m, level, [&](ScriptObject& actor) {
                Field<ScriptObject*>(m, actor, u"WorldInfo") = &info;
                Field<ScriptObject*>(m, actor, u"PhysicsVolume") = &Everywhere(m, state, info);
                ResizeArray(ElementOf(m, actor, u"GeneratedEvents"), Field<ScriptArray>(m, actor, u"GeneratedEvents"), 0);
            });
            return level;
        }

        // 825FFF48: the parts of its next 25 actors. Those with very many of them get a turn of their own.
        void EnterParts(ScriptMachine& m, EngineState& state, Level& level)
        {
            Level::Arrival& a = level.arrival;
            if (a.next_part == 0) // 82600140: first what shows its own walls
                for (ScriptObject* const walls : level.shown_walls)
                    if (m.Use(walls))
                        AttachComponent(m, state, *walls, nullptr, Matrix::FromRotationAndOrigin({}, {}));
            bool alone = false;
            for (size_t i = 0, most = std::min<size_t>(25, level.actors.size() - a.next_part); i < most && !alone; i++)
            {
                ScriptObject* const actor = m.Use(level.actors[a.next_part]);
                alone = actor && (Is(m, *actor, u"Engine.StaticMeshCollectionActor") || Is(m, *actor, u"Engine.ProcBuilding"));
                if (alone && i != 0)
                    break;
                a.next_part++;
                if (!actor)
                    continue;
                RemoveComponents(m, state, *actor); // function 780
                if (!Field<bool>(m, *actor, u"bDeleteMe") && !actor->pending_kill && !actor->is_template)
                    UpdateActorComponents(m, state, *actor);
            }
            if (a.next_part == level.actors.size())
                a.next_part = 0, a.parts = true;
        }

        void EnterBodies(ScriptMachine& m, EngineState& state, Level& level) // 827A5238
        {
            Level::Arrival& a = level.arrival;
            const Watch watch(state);
            while (a.next_body < level.actors.size() && watch.Spent() < kTurn)
                if (ScriptObject* const actor = m.Use(level.actors[a.next_body++]))
                    MakeBodies(m, state, *actor);
            if (a.next_body == level.actors.size())
                a.next_body = 0, a.bodies = true;
        }

        // The level's event graphs go into that of the level that asks for it, or else into the world's
        void EnterGraphs(ScriptMachine& m, EngineState& state, const Level& level)
        {
            Level& main = state.levels.at(0);
            if (main.graphs.empty()) // the original makes one
                throw NotWritten("a world without an event graph");
            ScriptObject* around = main.graphs[0];
            const std::u16string package = PackageOf(m, level.object);
            const ScriptArray& parts = Field<ScriptArray>(m, Needed(WorldInfo(state)), u"StreamingLevels");
            bool found = false;
            for (int32_t i = 0; i < parts.count && !found; i++)
            {
                ScriptObject* const part = m.Use(At(parts, i));
                ScriptObject* const loaded = part && Is(m, *part, u"Engine.LevelStreamingPersistent") ? Of(m, *part, u"LoadedLevel") : nullptr;
                const Level* const other = loaded && loaded != level.object ? FindLevel(state, loaded) : nullptr;
                ScriptObject* const info = other && !other->actors.empty() ? m.Use(other->actors[0]) : nullptr;
                if (info && !other->graphs.empty() && other->graphs[0] && Streams(m, *info, package))
                    around = other->graphs[0], found = true;
            }
            for (ScriptObject* const graph : level.graphs)
                if (graph)
                {
                    JoinSequence(m, *m.Use(graph), Needed(around));
                    StartSequence(m, *graph, &state); // function 464
                }
        }

        // As much of its way as there is time for in this frame; whether it is there
        bool Arrive(ScriptMachine& m, EngineState& state, ScriptObject& object, const Vector& moved)
        {
            Watch watch(state);
            state.level_enters = true;
            const struct Done
            {
                bool& flag;
                ~Done() { flag = false; }
            } done{ state.level_enters };
            if (state.arriving.level && state.arriving.level != &object)
                return false;
            Level* const known = FindLevel(state, &object);
            Level& level = known && known->arrival.placed ? *known : Enter(m, state, object, moved);
            Level::Arrival& a = level.arrival;
            const auto step = [&](bool& done, const auto& act) {
                if (done)
                    return true;
                act();
                done = true;
                return !watch.IsOver();
            };
            level.leaving = false;
            if (!step(a.placed, [] {}))
                return false;
            if (!a.parts)
            {
                do
                    EnterParts(m, state, level);
                while (!watch.IsOver() && !a.parts);
                if (!a.parts)
                    return false;
            }
            if (!step(a.walls, [&] { MakeWalls(m, state, level); }))
                return false;
            if (!a.bodies)
                EnterBodies(m, state, level);
            if (!a.bodies)
                return false;
            if (!state.arriving.told)
            {
                state.arriving.told = true;
                const double from = watch.Now();
                TellOfArrival(m, state, object);
                const double spent = watch.Now() - from;
                watch.Forgive(spent);
                if (spent >= 0.2)
                    return false;
            }
            return step(a.started, [&] { StartActors(m, state, level); }) && step(a.begun, [&] {
                bool& starts = Field<bool>(m, Needed(WorldInfo(state)), u"bStartup");
                starts = true;
                BeginLevel(m, state, level);
                starts = false;
            }) && step(a.connected, [&] { ConnectWays(m, state, level, false); }) && step(a.graphs, [&] { EnterGraphs(m, state, level); }) &&
                (step(a.sorted, [&] { SortActors(m, level); }), true);
        }

        // Whether a part is wanted: functions 284 and 288 of its class
        struct Wanted
        {
            bool loaded, visible;
        };
        Wanted WantedNow(ScriptMachine& m, EngineState& state, ScriptObject& part)
        {
            if (Is(m, part, u"Engine.LevelStreamingKismet")) // 8276B420, 8276B430
                return { Field<bool>(m, part, u"bShouldBeLoaded"), Field<bool>(m, part, u"bShouldBeVisible") };
            bool always = true; // 82A84CA8
            if (Is(m, part, u"Engine.LevelStreamingAlwaysLoaded")) // 8276B480
            {
                ScriptObject* const game = Of(m, Needed(WorldInfo(state)), u"Game");
                always = !game || !Field<ScriptObject*>(m, *game, u"MyAutoTestManager") || Field<bool>(m, part, u"bShouldBeLoaded");
            }
            else if (!Is(m, part, u"Engine.LevelStreamingPersistent"))
                throw NotWritten("a part of the world that comes and goes by itself");
            return { always, always }; // 8276AFD8
        }
    }

    void StartActors(ScriptMachine& m, EngineState& state, Level& level) // 826019E8
    {
        ScriptObject* const everywhere = &Everywhere(m, state, Needed(WorldInfo(state)));
        EachActor(m, level, [&](ScriptObject& actor) {
            if (Field<bool>(m, actor, u"bDeleteMe") || actor.pending_kill)
                return;
            Field<float>(m, actor, u"LastRenderTime") = -std::numeric_limits<float>::max();
            Field<ScriptObject*>(m, actor, u"PhysicsVolume") = everywhere;
            ResizeArray(ElementOf(m, actor, u"Touching"), Field<ScriptArray>(m, actor, u"Touching"), 0);
            if (!Field<bool>(m, actor, u"bScriptInitialized") || !actor.state)
                m.StartStates(actor);
        });
    }

    void BeginLevel(ScriptMachine& m, EngineState& state, Level& level) // 82601BA8
    {
        EnterMarks(m, state, level);
        const auto begun = [&](ScriptObject& actor) -> bool& { return Field<bool>(m, actor, u"bScriptInitialized"); };
        const auto still = [&](ScriptObject& actor) { return Field<bool>(m, actor, u"bStatic") && !Field<bool>(m, actor, u"bRouteBeginPlayEvenIfStatic"); };
        std::vector<ScriptObject*> volumes;
        EachActor(m, level, [&](ScriptObject& actor) {
            if (!begun(actor) && !still(actor))
                BeforePlay(m, state, actor);
            if (Is(m, actor, u"Engine.Volume") && !Field<bool>(m, actor, u"bBlockActors")) // function 752
                volumes.push_back(&actor);
        });
        EachActor(m, level, [&](ScriptObject& actor) {
            if (!begun(actor))
                EnterVolumes(m, state, actor, volumes);
            if (!still(actor))
            {
                const ScriptArray& parts = Field<ScriptArray>(m, actor, u"Components");
                for (int32_t i = 0; i < parts.count; i++)
                    if (ScriptObject* const part = m.Use(At(parts, i)); part && Field<bool>(m, *part, u"bAttached"))
                        BeginComponent(m, state, *part);
            }
            if (begun(actor))
                return;
            if (still(actor))
                begun(actor) = true;
            else
                BeginPlay(m, state, actor);
        });
    }

    void SortActors(ScriptMachine& m, Level& level)
    {
        std::vector<ScriptObject*> sorted(level.actors.begin(), level.actors.begin() + ptrdiff_t(std::min<size_t>(2, level.actors.size())));
        sorted.resize(2);
        level.with_tick.clear();
        const auto add = [&](const auto& fits) {
            for (size_t i = 2; i < level.actors.size(); i++)
                if (ScriptObject* const actor = m.Use(level.actors[i]); actor && !Field<bool>(m, *actor, u"bDeleteMe") && fits(*actor))
                    sorted.push_back(actor);
        };
        const auto stands = [&](ScriptObject& actor) { return Field<bool>(m, actor, u"bStatic"); };
        add([&](ScriptObject& actor) { return stands(actor) && Field<uint8_t>(m, actor, u"RemoteRole") == 0; });
        add([&](ScriptObject& actor) { return stands(actor) && Field<uint8_t>(m, actor, u"RemoteRole") != 0; });
        level.first_dynamic = sorted.size();
        add([&](ScriptObject& actor) { return !stands(actor); });
        for (size_t i = level.first_dynamic; i < sorted.size(); i++)
            if (!Field<bool>(m, *sorted[i], u"bTickIsDisabled")) // 825FF478: it looks whether the actor is there and adds it in any case
                level.with_tick.push_back(sorted[i]);
        level.actors = std::move(sorted);
    }

    void EnterAll(ScriptMachine& m, EngineState& state, Level& level, bool bodies)
    {
        if (!bodies)
            for (bool& done = level.arrival.parts; !std::exchange(done, false);)
                EnterParts(m, state, level);
        else // 82765D70: all of them at once, also those of a level that has had this before, and the note stays
            for (level.arrival.bodies = false; !level.arrival.bodies;)
                EnterBodies(m, state, level);
    }

    Level* FindLevel(EngineState& state, const ScriptObject* object)
    {
        for (std::vector<Level>* const levels : { &state.levels, &state.hidden_levels })
            if (const auto it = std::ranges::find_if(*levels, [&](const Level& l) { return l.object == object; }); it != levels->end())
                return &*it;
        return nullptr;
    }

    void AddToWorld(ScriptMachine& m, EngineState& state, ScriptObject& part, const Vector& moved)
    {
        ScriptObject& object = Needed(Of(m, part, u"LoadedLevel"));
        state.levels_to_show.insert(&object);
        const bool there = Arrive(m, state, object, moved);
        Level* const level = FindLevel(state, &object);
        if (there)
        {
            state.levels_to_show.erase(&object);
            level->arrival = {};
            state.arriving = {};
            TellPlayers(m, state, object, true);
            Field<bool>(m, part, u"bHasBeenAddedToWorld") = true;
        }
        else if (level)
            level->leaving = true; // nobody sees its actors yet
        Field<bool>(m, part, u"bIsVisible") = there;
    }

    void TakeFromWorld(ScriptMachine& m, EngineState& state, ScriptObject& part)
    {
        ScriptObject& object = Needed(Of(m, part, u"LoadedLevel"));
        TellOfLeaving(m, state, object);
        if (state.arriving.level)
            return;
        const auto it = std::ranges::find_if(state.levels, [&](const Level& l) { return l.object == &object; });
        if (it == state.levels.end())
        {
            if (std::ranges::none_of(state.hidden_levels, [&](const Level& l) { return l.object == &object; }))
                throw ScriptError("a level to be hidden that is not in the world");
            // Two parts of the world have the same level, and it went with the first one: nothing of it is there any more
            Field<bool>(m, part, u"bHasBeenAddedToWorld") = false;
            TellPlayers(m, state, object, false);
            Field<bool>(m, part, u"bIsVisible") = false;
            return;
        }
        Level& level = *it;
        ConnectWays(m, state, level, true);
        for (ScriptObject* const graph : level.graphs)
            if (graph)
            {
                StepGoes(m, state, *m.Use(graph));
                if (ScriptObject* const around = Of(m, *graph, u"ParentSequence"))
                    for (const char16_t* const list : { u"SequenceObjects", u"NestedSequences" })
                    {
                        ScriptArray& all = Field<ScriptArray>(m, *around, list);
                        for (int32_t i = all.count; i-- > 0;)
                            if (At(all, i) == graph)
                                RemoveFromArray(ElementOf(m, *around, list), all, i, 1);
                    }
            }
        Field<bool>(m, part, u"bHasBeenAddedToWorld") = false;
        EachActor(m, level, [&](ScriptObject& actor) {
            EndBodies(m, state, actor);
            Field<bool>(m, actor, u"bScriptInitialized") = false;
        });
        // People of the level are none of the world's any more; the others look for new ground
        for (ScriptObject** at = &Field<ScriptObject*>(m, Needed(WorldInfo(state)), u"PawnList"); *at;)
        {
            ScriptObject& pawn = *m.Use(*at);
            ScriptObject*& next = Field<ScriptObject*>(m, pawn, u"NextPawn");
            if (Lies(m, &pawn, object))
                *at = next;
            else
                Field<bool>(m, pawn, u"bForceFloorCheck") = true, at = &next;
        }
        for (ScriptObject* const walls : level.shown_walls) // 825FFC08
            if (m.Use(walls))
                DetachComponent(m, state, *walls);
        EachActor(m, level, [&](ScriptObject& actor) { RemoveComponents(m, state, actor); });
        EndWalls(state, level);
        level.arrival = {};
        state.hidden_levels.push_back(std::move(level));
        state.levels.erase(it);
        TellPlayers(m, state, object, false);
        Field<bool>(m, part, u"bIsVisible") = false;
    }

    void ForgetWays(ScriptMachine& m, EngineState& state, ScriptObject& controller, const ScriptObject& level)
    {
        const auto waits_no_more = [&] { (controller.state ? *controller.state : throw ScriptError("somebody without a state")).latent_action = 0; };
        if (ScriptObject* const pawn = Of(m, controller, u"Pawn"))
        {
            if (Lies(m, Of(m, *pawn, u"Anchor"), level))
                SetAnchor(m, state, *pawn, nullptr);
            if (ScriptObject*& last = Field<ScriptObject*>(m, *pawn, u"LastAnchor"); last && Lies(m, m.Use(last), level))
                last = nullptr;
        }
        ScriptArray& way = Field<ScriptArray>(m, controller, u"RouteCache");
        for (int32_t i = 0; i < way.count; i++)
            if (Lies(m, m.Use(At(way, i)), level))
            {
                ResizeArray(ElementOf(m, controller, u"RouteCache"), way, 0);
                waits_no_more();
                break;
            }
        if (ScriptObject*& goal = Field<ScriptObject*>(m, controller, u"MoveTarget"); goal && Lies(m, m.Use(goal), level))
            goal = nullptr, waits_no_more();
        for (const char16_t* const path : { u"CurrentPath", u"NextRoutePath" })
            if (ScriptObject*& on = Field<ScriptObject*>(m, controller, path); on && Lies(m, Of(m, *m.Use(on), u"Start"), level))
                on = nullptr;
    }

    void StepGoes(ScriptMachine& m, EngineState& state, ScriptObject& op)
    {
        const auto is = [&](const char16_t* cls) { return Is(m, op, cls); };
        if (is(u"Engine.Sequence")) // 826E6EC0
        {
            const ScriptArray& all = Field<ScriptArray>(m, op, u"SequenceObjects");
            for (int32_t i = 0; i < all.count; i++)
                if (ScriptObject* const one = m.Use(At(all, i)))
                    StepGoes(m, state, *one);
        }
        else if (is(u"Engine.SeqAct_PlaySound")) // 826E1C40
        {
            if (Field<bool>(m, op, u"bActive"))
                StopSoundStep(m, state, op);
        }
        else if (is(u"Engine.SeqAct_Interp")) // 825D3450
        {
            ForgetFilm(m, state, op);
            if (ScriptObject* const copy = Of(m, op, u"ReplicatedActor"))
                RemoveActor(m, state, *copy);
            const ScriptArray& actors = Field<ScriptArray>(m, op, u"LatentActors");
            for (int32_t i = 0; i < actors.count; i++)
                if (ScriptObject* const actor = m.Use(At(actors, i)))
                {
                    ScriptArray& all = Field<ScriptArray>(m, *actor, u"LatentActions");
                    for (int32_t k = all.count; k-- > 0;)
                        if (At(all, k) == &op)
                            RemoveFromArray(ElementOf(m, *actor, u"LatentActions"), all, k, 1);
                }
        }
        else if (is(u"SHGame.SeqAct_StaticCamera")) // 82C09460
        {
            if (is(u"SHGame.SeqAct_RemoteCamera")) // 82C08710
                throw NotWritten("a camera that shows something elsewhere, when its level goes");
            EndCamera(m, state, op);
        }
        else if (is(u"SHGame.SeqAct_Puzzle") || is(u"SHGame.SeqAct_RedeemCode"))
            PuzzleGoes(m, state, op);
        else if (is(u"SHGame.SeqAct_AIPawnFactory")) // 82C728B0
        {
            if (state.saves)
                RemoveFromSaves(m, *state.saves, &op, Persons::ClassObject(m, m.Program().Find(u"SHGame.AIPawnFactorySaveData")));
            if (int32_t& asked = Field<int32_t>(m, op, u"m_UniqueLoadingID"); asked > 0)
                ForgetRequest(m, state, asked), asked = 0;
        }
        else if (is(u"OurGameOnlineSubsystem.SeqAct_SignIn")) // 82A52A78
            SignInGoes(m, state, op);
        else if (is(u"GameFramework.SeqAct_GameCrowdSpawner")) // 8294AC50
            throw NotWritten("a crowd when its level goes");
    }

    void UpdateStreaming(ScriptMachine& m, EngineState& state)
    {
        // The original stops here while somebody edits the world, or it is about to end (World + 684).
        ScriptObject& info = Needed(WorldInfo(state));
        ScriptArray& parts = Field<ScriptArray>(m, info, u"StreamingLevels");
        for (int32_t i = 0; i < parts.count; i++)
        {
            ScriptObject* const found = m.Use(At(parts, i));
            if (!found)
                continue;
            ScriptObject& part = *found;
            ScriptObject*& level = Field<ScriptObject*>(m, part, u"LoadedLevel");
            const bool enters = level && state.levels_to_show.contains(level), goes = Field<bool>(m, part, u"bIsRequestingUnloadAndRemoval"), blocks = Field<bool>(m, part, u"bShouldBlockOnLoad");
            const bool background = Field<bool>(m, Needed(state.engine), u"bUseBackgroundLevelStreaming");
            Wanted wanted{ enters || (!background && !goes), enters };
            if (!goes)
            {
                const Wanted now = WantedNow(m, state, part);
                wanted.loaded = wanted.loaded || now.loaded;
                wanted.visible = wanted.visible || (wanted.loaded && now.visible);
            }
            const bool waits = !state.levels_to_unload.empty();
            const bool may_load = blocks || !(waits || state.level_requests < 0 ||
                                             (state.level_requests == 0 && state.loads && state.loads() && Field<float>(m, info, u"TimeSeconds") > 1.0f));
            if (waits && wanted.loaded && !level) // room is made for it soon
                state.unclean = Field<float>(m, *state.engine, u"TimeBetweenPurgingPendingKillObjects") + 1.0f;

            bool& pending = Field<bool>(m, part, u"bHasLoadRequestPending");
            if (wanted.loaded && !level && !pending)
            {
                const ScriptName package = Field<ScriptName>(m, part, u"PackageName");
                const auto there = std::ranges::find_if(state.hidden_levels, [&](const Level& l) { return m.NameFrom(PackageOf(m, l.object)) == package; });
                if (there != state.hidden_levels.end())
                    level = there->object;
                else if (may_load)
                {
                    if (!state.load_level)
                        throw NotWritten("a part of the world that is not loaded yet");
                    state.load_level(m.World().Names().Text(package)); // 82316DD8
                    state.chapter.level_was_asked_for = true;
                    pending = !level;
                }
            }
            if (pending && blocks && wanted.loaded)
                Field<bool>(m, info, u"bRequestedBlockOnAsyncLoading") = true;

            bool& unloads = Field<bool>(m, part, u"bHasUnloadRequestPending");
            const bool& visible = Field<bool>(m, part, u"bIsVisible");
            if (level)
            {
                pending = false;
                if (wanted.visible && !visible)
                {
                    const Vector to = Field<Vector>(m, part, u"Offset");
                    const Vector from = std::exchange(Field<Vector>(m, part, u"OldOffset"), to);
                    AddToWorld(m, state, part, { to.x - from.x, to.y - from.y, to.z - from.z });
                }
                else if (!wanted.visible && visible)
                    TakeFromWorld(m, state, part);
                if (wanted.loaded || visible) // 8276B688
                    std::erase(state.levels_to_unload, &part), unloads = false;
                else if (!unloads)
                {
                    if (std::ranges::find(state.levels_to_unload, &part) == state.levels_to_unload.end())
                        state.levels_to_unload.push_back(&part);
                    unloads = true;
                }
            }
            else if (background)
                unloads = false;
            if (goes && !wanted.loaded && !visible)
                RemoveFromArray(ElementOf(m, info, u"StreamingLevels"), parts, i--, 1);
        }
    }

    void LevelHasCome(ScriptMachine& m, EngineState& state, const std::u16string& package, ScriptObject* level)
    {
        if (!level || !WorldInfo(state))
            return;
        state.hidden_levels.push_back(ReadLevel(m, state, *level));
        const ScriptName name = m.NameFrom(package);
        const ScriptArray& parts = Field<ScriptArray>(m, Needed(WorldInfo(state)), u"StreamingLevels");
        for (int32_t i = 0; i < parts.count; i++)
            if (ScriptObject* const part = m.Use(At(parts, i)); part && Field<ScriptName>(m, *part, u"PackageName") == name)
            {
                Field<ScriptObject*>(m, *part, u"LoadedLevel") = level;
                std::erase(state.levels_to_unload, part), Field<bool>(m, *part, u"bHasUnloadRequestPending") = false;
            }
    }

    void GiveBackLevels(ScriptMachine& m, EngineState& state)
    {
        const auto goes = [&](ScriptObject& actor) { // function 800: 824AB0B8, and for the marks of ways 82673130
            const auto all_of = [&](const char16_t* list) {
                const ScriptArray& all = Field<ScriptArray>(m, actor, list);
                for (int32_t i = 0; i < all.count; i++)
                    if (ScriptObject* const one = At(all, i))
                        one->pending_kill = true;
            };
            all_of(u"Components"), all_of(u"AllComponents");
            if (Is(m, actor, u"Engine.NavigationPoint"))
                all_of(u"PathList");
            actor.pending_kill = true;
        };
        const std::function<void(ScriptObject&)> graph_goes = [&](ScriptObject& graph) { // 826D5958
            graph.pending_kill = true;
            const ScriptArray &steps = Field<ScriptArray>(m, graph, u"SequenceObjects"), &nested = Field<ScriptArray>(m, graph, u"NestedSequences");
            for (int32_t i = 0; i < steps.count; i++)
                if (ScriptObject* const step = At(steps, i))
                    step->pending_kill = true;
            for (int32_t i = 0; i < nested.count; i++)
                if (ScriptObject* const inner = At(nested, i))
                    graph_goes(*inner);
        };
        for (ScriptObject* const part : std::exchange(state.levels_to_unload, {}))
        {
            ScriptObject& object = Needed(Of(m, *part, u"LoadedLevel"));
            const auto level = std::ranges::find_if(state.hidden_levels, [&](const Level& l) { return l.object == &object; });
            if (std::ranges::any_of(state.levels, [&](const Level& l) { return l.object == &object; }))
                throw ScriptError("a level that goes while it is in the world");
            object.pending_kill = true;
            if (level != state.hidden_levels.end()) // else the whole world has ended, and everything in it goes anyway
            {
                for (ScriptObject* const actor : level->actors) // the original takes the player's body and light away with a figure that still wears them
                    if (actor && Is(m, *actor, u"SHGame.PlayerSkeletalMeshActor"))
                        EndFigure(m, state, *actor, true);
                for (ScriptObject* const actor : level->actors)
                    if (actor)
                        goes(*actor);
                for (ScriptObject* const graph : level->graphs)
                    if (graph)
                        graph_goes(*graph);
                state.hidden_levels.erase(level);
            }
            Field<ScriptObject*>(m, *part, u"LoadedLevel") = nullptr, Field<bool>(m, *part, u"bHasUnloadRequestPending") = false;
        }
    }
}
