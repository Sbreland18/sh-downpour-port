// Parts of a level that come and go while it is played, made here (no game data): how one enters the world and leaves it, when it does, what
// begins with it, and what becomes of ways that lead through it. The comparison with the original is native/parity/streaming_parity.inl.

#include "things_people.h"

#include "begin_play.h"
#include "level_steps.h"
#include "level_streaming.h"
#include "sequences.h"

namespace
{
    struct Streaming : Things
    {
        explicit Streaming(ScriptProgram& given) : Things(given) {}

        std::unique_ptr<Holder> kept;
        ScriptObject *player = nullptr, *everywhere = nullptr;
        auto nth(ScriptObject& o, const char16_t* n, int32_t i) -> ScriptObject* { return i < list(o, n).count ? slot_of(o, n, i) : nullptr; }
        auto world() -> Person&
        {
            of_kind = u"SHGame.SHPawn";
            kept = std::make_unique<Holder>(holder());
            Person& p = world_of(*kept);
            p.state.transient = &make(u"Engine.Object"), p.state.engine = &make(u"Engine.GameEngine");
            yes(*p.state.engine, u"bUseBackgroundLevelStreaming") = true, real(*p.state.engine, u"TimeBetweenPurgingPendingKillObjects") = 60;
            in(*p.info, u"PhysicsVolume") = everywhere = &make(u"Engine.PhysicsVolume"), count(*everywhere, u"Priority") = -1000000;
            ScriptObject& one = make(u"Engine.LocalPlayer");
            in(one, u"Actor") = player = &make(u"Engine.PlayerController"), put(*p.state.engine, u"GamePlayers", nullptr), put(*p.state.engine, u"GamePlayers", &one);
            p.state.levels[0].graphs = { &make(u"Engine.Sequence") };
            return p;
        }
        // A level that is loaded, and the part of the world that it is
        auto loaded(Person& p, const char16_t* cls = u"Engine.LevelStreamingKismet") -> ScriptObject&
        {
            ScriptObject &part = make(cls), &level = make(u"Engine.Object");
            named(part, u"PackageName") = name(level.path.c_str()), put(*p.info, u"StreamingLevels", &part);
            Level& l = p.state.hidden_levels.emplace_back();
            l.object = &level, l.actors = { &inside(level, make(u"Engine.WorldInfo")), nullptr };
            return part;
        }
        auto inside(ScriptObject& level, ScriptObject& actor) -> ScriptObject& { return in(actor, u"Outer") = &level, actor; }
        auto level_of(Person& p, const ScriptObject& part) -> Level&
        {
            for (auto* const all : { &p.state.levels, &p.state.hidden_levels })
                for (Level& l : *all)
                    if (named(const_cast<ScriptObject&>(part), u"PackageName") == name(l.object->path.c_str()))
                        return l;
            throw ScriptError("no such level");
        }
        auto wants(ScriptObject& part, bool there, bool seen) { yes(part, u"bShouldBeLoaded") = there, yes(part, u"bShouldBeVisible") = seen; }
        // A box from -10 to 10 on each side of a place
        auto room(Person& p, const char16_t* cls, const Vector& where) -> ScriptObject&
        {
            ScriptObject &area = make(cls), &shape_of = make(u"Engine.CylinderComponent"), &model = make(u"Engine.Object");
            in(area, u"CollisionComponent") = &shape_of, in(area, u"Brush") = &model, vector(area, u"Location") = where, real(area, u"DrawScale") = 1, vector(area, u"DrawScale3D") = { 1, 1, 1 };
            p.state.walls[&model].nodes = { { { 1, 0, 0 }, 10, -1, 1, true }, { { -1, 0, 0 }, 10, -1, -1, true } };
            return area;
        }
        auto mark(ScriptObject& level, int32_t number, const Vector& where) -> ScriptObject&
        {
            ScriptObject &point = inside(level, make(u"Engine.NavigationPoint")), &round = make(u"Engine.CylinderComponent");
            Inside(machine, point, u"NavGuid").Get<int32_t>(u"A") = number, vector(point, u"Location") = where, in(point, u"CylinderComponent") = &round, real(round, u"CollisionRadius") = 5;
            yes(point, u"bStatic") = true;
            return point;
        }
        auto way(ScriptObject& from, ScriptObject* to, int32_t number = 0) -> ScriptObject&
        {
            ScriptObject& one = make(u"Engine.ReachSpec");
            in(one, u"Start") = &from, yes(one, u"bAddToNavigationOctree") = true, Inside(machine, one, u"End").Get<ScriptObject*>(u"Actor") = to, Inside(machine, one, u"End").Inside(u"Guid").Get<int32_t>(u"A") = number;
            return put(from, u"PathList", &one), one;
        }
        auto end(ScriptObject& one) -> ScriptObject*& { return Inside(machine, one, u"End").Get<ScriptObject*>(u"Actor"); }
        auto in_tree(ScriptObject& one) { return Inside(machine, one, u"NavOctreeObject").Get<int32_t>(u"Dummy") != 0; }
        auto point_in_tree(ScriptObject& one) { return Inside(machine, one, u"NavOctreeObject").Inside(u"OctreeNode").Get<int32_t>(u"Dummy") != 0; }

        void Comes()
        {
            Person& p = world();
            ScriptObject &part = loaded(p), &level = *level_of(p, part).object, &still = inside(level, make(u"Engine.Actor")), &moves = inside(level, make(u"Engine.Actor")), &only_here = inside(level, make(u"Engine.Actor")), &quiet = inside(level, make(u"Engine.Actor")), &gone = inside(level, make(u"Engine.Actor")), &body = make(u"Engine.CylinderComponent");
            level_of(p, part).actors.insert(level_of(p, part).actors.end(), { &moves, &still, nullptr, &gone, &only_here, &quiet });
            yes(still, u"bStatic") = yes(only_here, u"bStatic") = yes(quiet, u"bTickIsDisabled") = yes(gone, u"bDeleteMe") = true, byte(still, u"RemoteRole") = 1;
            put(moves, u"Components", &body), real(body, u"Scale") = 1, vector(body, u"Scale3D") = { 1, 1, 1 }, real(moves, u"DrawScale") = 1, vector(moves, u"DrawScale3D") = { 1, 1, 1 };
            put(moves, u"GeneratedEvents", &body), put(moves, u"Touching", &still);
            ScriptObject &graph = make(u"Engine.Sequence"), &step = make(u"Engine.SequenceOp");
            put(graph, u"SequenceObjects", &step), level_of(p, part).graphs = { nullptr, &graph };
            const auto known = [&] { return p.state.levels.size() == 2; };
            UpdateStreaming(machine, p.state);
            Expect(!known() && in(part, u"LoadedLevel") == nullptr, "nobody wants it");
            wants(part, true, false), UpdateStreaming(machine, p.state);
            Expect(!known() && in(part, u"LoadedLevel") == &level && !yes(part, u"bIsVisible"), "it is there, but not in the world");
            wants(part, true, true), UpdateStreaming(machine, p.state);
            Expect(known() && p.state.hidden_levels.empty() && yes(part, u"bIsVisible") && yes(part, u"bHasBeenAddedToWorld") && p.state.levels_to_show.empty() && !p.state.arriving.level, "it is in the world");
            using All = std::vector<ScriptObject*>;
            Level& now = p.state.levels[1];
            Expect(now.actors == All{ now.actors[0], nullptr, &only_here, &still, &moves, &quiet } && now.first_dynamic == 4 && now.with_tick == All{ &moves } && !now.leaving, "those that never move come first, and who is gone is not there");
            Expect(in(moves, u"WorldInfo") == p.info && in(moves, u"PhysicsVolume") == everywhere && list(moves, u"GeneratedEvents").count == 0 && list(moves, u"Touching").count == 0 && yes(body, u"bAttached"), "they know the world and are in it");
            Expect(moves.state && yes(still, u"bScriptInitialized") && !gone.state && real(moves, u"LastRenderTime") < -1e30f && !yes(*p.info, u"bStartup"), "they have begun");
            ScriptObject& around = *p.state.levels[0].graphs[0];
            Expect(in(graph, u"ParentSequence") == &around && nth(around, u"SequenceObjects", 0) == &graph && nth(around, u"NestedSequences", 0) == &graph, "its event graph is in that of the world");

            // Another one, whose graph belongs to a part that asks for it
            ScriptObject &main = loaded(p, u"Engine.LevelStreamingPersistent"), &own = make(u"Engine.Sequence"), &wanted = loaded(p), &second = make(u"Engine.Sequence");
            level_of(p, main).graphs = { &own }, put(*level_of(p, main).actors[0], u"StreamingLevels", &wanted), level_of(p, wanted).graphs = { &second };
            wants(wanted, true, true), UpdateStreaming(machine, p.state);
            Expect(p.state.levels.size() == 4 && in(own, u"ParentSequence") == &around && in(second, u"ParentSequence") == &own, "or in that of the part that asks for it");

            // It goes
            ScriptObject &someone = inside(level, monster_()), &other = monster_();
            in(*p.info, u"PawnList") = &someone, in(someone, u"NextPawn") = &other;
            wants(part, true, false), UpdateStreaming(machine, p.state);
            Expect(p.state.levels.size() == 3 && p.state.hidden_levels.size() == 1 && !yes(part, u"bIsVisible") && !yes(part, u"bHasBeenAddedToWorld") && in(part, u"LoadedLevel") == &level, "it is out of the world, but still loaded");
            Expect(!yes(still, u"bScriptInitialized") && !yes(body, u"bAttached") && !p.state.hidden_levels[0].arrival.placed, "and so is what was in it");
            Expect(in(*p.info, u"PawnList") == &other && yes(other, u"bForceFloorCheck"), "its people are nobody's, the others look for new ground");
            Expect(list(around, u"SequenceObjects").count == 1 && list(around, u"NestedSequences").count == 1 && nth(around, u"NestedSequences", 0) == &own, "nor are its events");
            wants(part, true, true), UpdateStreaming(machine, p.state);
            Expect(p.state.levels.size() == 4 && yes(still, u"bScriptInitialized") && yes(part, u"bIsVisible"), "and it can come again");

            // It is not needed any more
            wants(part, false, false), UpdateStreaming(machine, p.state);
            Expect(!yes(part, u"bIsVisible") && yes(part, u"bHasUnloadRequestPending") && p.state.levels_to_unload == All{ &part }, "a part that nobody needs is given back");
            UpdateStreaming(machine, p.state);
            Expect(p.state.levels_to_unload.size() == 1, "once");
            wants(part, true, false), UpdateStreaming(machine, p.state);
            Expect(!yes(part, u"bHasUnloadRequestPending") && p.state.levels_to_unload.empty(), "unless it is wanted again before");
            const int32_t parts = list(*p.info, u"StreamingLevels").count;
            yes(part, u"bIsRequestingUnloadAndRemoval") = true, UpdateStreaming(machine, p.state);
            Expect(list(*p.info, u"StreamingLevels").count == parts - 1 && nth(*p.info, u"StreamingLevels", 0) == &main, "a part that is to go for good is no part any more");

            // Two parts with the same level
            ScriptObject &twice = loaded(p), &same = make(u"Engine.LevelStreamingKismet");
            named(same, u"PackageName") = named(twice, u"PackageName"), put(*p.info, u"StreamingLevels", &same), in(twice, u"LoadedLevel") = in(same, u"LoadedLevel") = level_of(p, twice).object;
            wants(twice, true, true), wants(same, true, true), UpdateStreaming(machine, p.state);
            ScriptObject& both = *level_of(p, twice).object;
            const bool seen = yes(twice, u"bIsVisible") && yes(same, u"bIsVisible") && in(same, u"LoadedLevel") == &both;
            wants(twice, false, false), wants(same, false, false), UpdateStreaming(machine, p.state);
            Expect(seen && !yes(twice, u"bIsVisible") && !yes(same, u"bIsVisible") && !both.pending_kill, "a level that is there for two parts goes for both");
            p.state.levels_to_unload = { &twice, &same }, GiveBackLevels(machine, p.state);
            Expect(both.pending_kill && !in(twice, u"LoadedLevel") && !in(same, u"LoadedLevel"), "and is given back once");

            // And is given back
            ScriptObject &late = loaded(p), &its = make(u"Engine.Sequence"), &nested = make(u"Engine.Sequence"), &inner = make(u"Engine.Sequence"), &later = loaded(p);
            put(its, u"SequenceObjects", &inner), put(its, u"NestedSequences", &nested);
            Level& kept = level_of(p, late);
            ScriptObject &object = *kept.object, &point = mark(object, 1, {}), &path = way(point, nullptr), &later_object = *level_of(p, later).object, &passer = make(u"Engine.Actor");
            kept.actors.push_back(&point), kept.graphs = { &its };
            const size_t hidden = p.state.hidden_levels.size();
            in(late, u"LoadedLevel") = &object, in(later, u"LoadedLevel") = &later_object, p.state.levels_to_unload = { &late }, yes(late, u"bHasUnloadRequestPending") = true, GiveBackLevels(machine, p.state);
            Expect(object.pending_kill && point.pending_kill && path.pending_kill && its.pending_kill && nested.pending_kill && inner.pending_kill && !passer.pending_kill && p.state.hidden_levels.size() == hidden - 1 &&
                       !in(late, u"LoadedLevel") && !yes(late, u"bHasUnloadRequestPending") && p.state.levels_to_unload.empty(), "with all that is in it");
            p.state.levels_to_unload = { &later };
            {
                Person& q = p;
                const auto levels = q.state.levels;
                q.state.levels.push_back(level_of(p, later));
                const bool refuses = fails([&] { GiveBackLevels(machine, p.state); }, "while it is in the world");
                q.state.levels = levels, q.state.hidden_levels.clear(), q.state.levels_to_unload = { &later }, GiveBackLevels(machine, p.state);
                Expect(refuses && later_object.pending_kill && !in(later, u"LoadedLevel"), "also after the world has ended, but not out of it");
            }
        }
        auto monster_() -> ScriptObject& { return make(u"SHGame.SHPawn"); }

        // A few milliseconds in each frame
        void Slowly()
        {
            Person& p = world();
            ScriptObject &part = loaded(p), &level = *level_of(p, part).object;
            for (int i = 0; i < 60; i++)
                level_of(p, part).actors.push_back(&inside(level, make(u"Engine.Actor")));
            double seconds = 0, step = 0.002;
            p.state.clock = [&] { return seconds += step; };
            wants(part, true, true);
            int frames = 0;
            bool hidden = true, together = true;
            for (; frames < 500 && !yes(part, u"bIsVisible"); frames++)
            {
                UpdateStreaming(machine, p.state);
                if (!yes(part, u"bIsVisible"))
                    hidden = hidden && level_of(p, part).leaving && p.state.arriving.level == &level && p.state.levels_to_show.contains(&level), together = together && !p.state.level_enters;
            }
            Expect(frames > 30 && frames < 500 && hidden && together, "one that takes long comes in many frames, and nobody sees it before");
            Expect(!level_of(p, part).leaving && p.state.levels_to_show.empty() && !p.state.arriving.level, "then it is there");

            // While one enters, no other one does, and none leaves
            ScriptObject &first = loaded(p), &second = loaded(p);
            for (int i = 0; i < 20; i++)
                level_of(p, first).actors.push_back(&inside(*level_of(p, first).object, make(u"Engine.Actor")));
            wants(first, true, true), wants(second, true, true), UpdateStreaming(machine, p.state), wants(part, true, false), UpdateStreaming(machine, p.state);
            Expect(p.state.arriving.level == level_of(p, first).object && !yes(second, u"bIsVisible") && yes(part, u"bIsVisible"), "one after the other");
            wants(first, false, false);
            for (int i = 0; i < 500 && (!yes(second, u"bIsVisible") || yes(first, u"bIsVisible")); i++)
                UpdateStreaming(machine, p.state);
            Expect(yes(second, u"bIsVisible") && !yes(first, u"bIsVisible") && !yes(part, u"bIsVisible"), "whoever began to come comes, and goes then");

        }

        void Asked()
        {
            Person& p = world();
            ScriptObject &part = make(u"Engine.LevelStreamingKismet"), &always = make(u"Engine.LevelStreamingAlwaysLoaded"), &odd = make(u"Engine.LevelStreaming");
            named(part, u"PackageName") = name(u"Cellar"), put(*p.info, u"StreamingLevels", nullptr), put(*p.info, u"StreamingLevels", &part);
            wants(part, true, false);
            const auto now = [&] { UpdateStreaming(machine, p.state); };
            Expect(fails(now, "not loaded yet"), "somebody has to load it");
            std::vector<std::u16string> asked;
            p.state.load_level = [&](const std::u16string& package) { asked.push_back(package); };
            now(), now();
            Expect(asked == std::vector<std::u16string>{ u"Cellar" } && yes(part, u"bHasLoadRequestPending") && !yes(*p.info, u"bRequestedBlockOnAsyncLoading"), "it is asked for once");
            yes(part, u"bShouldBlockOnLoad") = true, now();
            Expect(yes(*p.info, u"bRequestedBlockOnAsyncLoading"), "and waited for if the game cannot go on without it");
            yes(part, u"bHasLoadRequestPending") = yes(part, u"bShouldBlockOnLoad") = false;
            p.state.level_requests = -1, now(), p.state.level_requests = 0, p.state.loads = [] { return true; }, real(*p.info, u"TimeSeconds") = 2, now();
            Expect(asked.size() == 1, "not while something else is loaded");
            ScriptObject& waits = make(u"Engine.Object");
            p.state.level_requests = 1, p.state.levels_to_unload = { &waits }, now();
            Expect(asked.size() == 1 && p.state.unclean == 61, "nor before others are gone, for which it is time then");
            p.state.levels_to_unload.clear(), now();
            Expect(asked.size() == 2, "but then");
            yes(part, u"bHasLoadRequestPending") = false, p.state.level_requests = 0, real(*p.info, u"TimeSeconds") = 0.5f, now();
            Expect(asked.size() == 3, "and at the beginning");
            // it is there
            Level& level = p.state.hidden_levels.emplace_back();
            level.object = in(part, u"LoadedLevel") = &make(u"Engine.Object"), now();
            Expect(!yes(part, u"bHasLoadRequestPending"), "until it is there");

            p.state.hidden_levels.clear(), ResizeArray(ElementOf(machine, *p.info, u"StreamingLevels"), list(*p.info, u"StreamingLevels"), 0), asked.clear();
            named(always, u"PackageName") = name(u"Roof"), put(*p.info, u"StreamingLevels", &always), now();
            Expect(asked == std::vector<std::u16string>{ u"Roof" }, "some are always wanted");
            yes(*p.state.engine, u"bUseBackgroundLevelStreaming") = false, wants(part, false, false), in(part, u"LoadedLevel") = nullptr, yes(always, u"bHasLoadRequestPending") = false, put(*p.info, u"StreamingLevels", &part), now();
            Expect(asked.size() == 3 && asked[2] == u"Cellar", "without that all of them");
            put(*p.info, u"StreamingLevels", &odd);
            Expect(fails(now, "comes and goes by itself"), "others are not known");
        }

        void Refuses()
        {
            Person& p = world();
            ScriptObject& part = loaded(p);
            const auto comes = [&] { in(part, u"LoadedLevel") = level_of(p, part).object, AddToWorld(machine, p.state, part, vector(part, u"Offset")); };
            in(part, u"LoadedLevel") = nullptr;
            Expect(fails([&] { AddToWorld(machine, p.state, part); }, "without something"), "a part without a level");
            vector(part, u"Offset") = { 0, 0, 1 };
            Expect(fails(comes, "somewhere else"), "one that was moved");
            vector(part, u"Offset") = {}, level_of(p, part).has_walls = true, p.state.arriving = {}, p.state.bodies = true;
            Expect(fails(comes, "not read"), "one of brushes without their file"), p.state.bodies = false;
            level_of(p, part).has_walls = false, level_of(p, part).graphs = { &make(u"Engine.Sequence") }, std::swap(p.state.levels[0].graphs, level_of(p, part).graphs), p.state.levels[0].graphs.clear();
            Expect(fails(comes, "without an event graph"), "a world without events");
            p.state.arriving = {}, p.state.levels.resize(1);
            Expect(fails([&] { TakeFromWorld(machine, p.state, part); }, "not in the world"), "one that is not there cannot go");
            ScriptObject& nowhere = make(u"Engine.LevelStreamingKismet");
            in(nowhere, u"LoadedLevel") = &make(u"Engine.Object");
            Expect(fails([&] { AddToWorld(machine, p.state, nowhere); }, "not loaded"), "nor one come that nobody loaded");
        }

        // A level's own walls are shown while it is there
        void Shown()
        {
            Person& p = world();
            ScriptObject &part = loaded(p), &shown = make(u"Engine.ModelComponent"), &model = make(u"Engine.Object");
            real(shown, u"Scale") = 1, vector(shown, u"Scale3D") = { 1, 1, 1 };
            level_of(p, part).shown_walls = { nullptr, &shown };
            BrushTree& tree = p.state.walls[&model];
            tree.nodes.resize(2), tree.nodes[0].count = 2, tree.nodes[1].first = 2, tree.nodes[1].count = 1;
            tree.corners = { { 1, 2, 3 }, { 7, 2, 5 }, { 100, 100, 100 } };
            p.state.wall_parts[&shown] = { &model, { 0 } };
            wants(part, true, true), UpdateStreaming(machine, p.state);
            const Members bounds = Inside(machine, shown, u"Bounds");
            Expect(yes(shown, u"bAttached") && bounds.Get<Vector>(u"Origin") == Vector{ 4, 2, 4 } && bounds.Get<Vector>(u"BoxExtent") == Vector{ 3, 0, 1 } && bounds.Get<float>(u"SphereRadius") == std::sqrt(10.0f), "walls as large as what is shown of them");
            wants(part, true, false), UpdateStreaming(machine, p.state);
            Expect(!yes(shown, u"bAttached"), "and gone with their level");
            p.state.walls.clear(), wants(part, true, true), UpdateStreaming(machine, p.state);
            Expect(yes(shown, u"bAttached") && bounds.Get<Vector>(u"BoxExtent").x == 262144, "without the walls themselves it could be anywhere");
            wants(part, true, false), UpdateStreaming(machine, p.state), p.state.wall_parts.clear(), wants(part, true, true);
            Expect(fails([&] { UpdateStreaming(machine, p.state); }, "in no package"), "walls of no package");
        }

        // The ways of those who walk by themselves
        void Ways()
        {
            Person& p = world();
            ScriptObject &part = loaded(p), &level = *level_of(p, part).object, &here_ = *p.state.levels[0].object;
            ScriptObject &old = mark(here_, 1, { 0, 0, 0 }), &a = mark(level, 2, { 100, 0, 0 }), &b = mark(level, 3, { 200, 0, 0 }), &near_ = mark(level, 4, { 205, 0, 0 });
            ScriptObject &to_a = way(old, nullptr, 2), &a_to_b = way(a, &b), &b_to_a = way(b, &a), &close_ = way(b, &near_), &to_old = way(a, nullptr, 1), &nowhere = way(a, nullptr, 99);
            const auto chain = [&](Level& l, std::initializer_list<ScriptObject*> all) {
                l.marks.first_point = *all.begin(), l.marks.last_point = *(all.end() - 1);
                for (auto it = all.begin(); it + 1 != all.end(); ++it)
                    in(**it, u"nextNavigationPoint") = it[1];
                for (ScriptObject* one : all)
                    l.actors.push_back(one);
            };
            chain(p.state.levels[0], { &old }), chain(level_of(p, part), { &a, &b, &near_ });
            in(*p.info, u"NavigationPointList") = &old, in(near_, u"nextNavigationPoint") = nullptr;
            for (ScriptObject* one : { &old, &a })
                yes(*one, u"bHasCrossLevelPaths") = true;
            const Members volume = more(a, u"Volumes");
            volume.Inside(u"Guid").Get<int32_t>(u"A") = 1;
            p.state.levels[0].across = { &old, nullptr }, level_of(p, part).across = { &a };
            wants(part, true, true), UpdateStreaming(machine, p.state);
            Expect(in(*p.info, u"NavigationPointList") == &a && in(near_, u"nextNavigationPoint") == &old, "the world knows its marks, the newest first");
            Expect(end(to_a) == &a && end(to_old) == &old && !end(nowhere) && volume.Get<ScriptObject*>(u"Actor") == &old, "ways lead from one level to the other, those that lead somewhere");
            Expect(point_in_tree(a) && in_tree(a_to_b) && !in_tree(b_to_a) && yes(b_to_a, u"bAddToNavigationOctree") && !in_tree(close_) && !yes(close_, u"bAddToNavigationOctree"), "a way that is long enough is known by its place, in one direction");

            // Somebody who is on the way
            ScriptObject &walks = make(u"SHGame.SHAIController"), &man = make(u"SHGame.SHPawn");
            in(*p.info, u"ControllerList") = &walks, in(walks, u"Pawn") = &man, in(man, u"Anchor") = &b, in(b, u"AnchoredPawn") = &man, in(man, u"LastAnchor") = &a, put(walks, u"RouteCache", &old), put(walks, u"RouteCache", &a);
            in(walks, u"MoveTarget") = &near_, in(walks, u"CurrentPath") = &a_to_b, in(walks, u"NextRoutePath") = &to_a;
            machine.StartStates(walks);
            if (walks.state)
                walks.state->latent_action = 500;
            wants(part, true, false), UpdateStreaming(machine, p.state);
            Expect(!in(man, u"Anchor") && !in(man, u"LastAnchor") && list(walks, u"RouteCache").count == 0 && !in(walks, u"MoveTarget") && !in(walks, u"CurrentPath") && in(walks, u"NextRoutePath") == &to_a && walks.state->latent_action == 0, "whoever is on a way through it is on none");
            Expect(!end(to_a) && end(to_old) == &old && end(a_to_b) == &b, "ways into it lead nowhere");
            Expect(in(*p.info, u"NavigationPointList") == &old && !in(near_, u"nextNavigationPoint") && !point_in_tree(a) && !yes(a_to_b, u"bAddToNavigationOctree"), "nobody knows its marks");

            // One in the middle of the list
            ScriptObject& third = loaded(p);
            chain(level_of(p, third), { &mark(*level_of(p, third).object, 7, { 0, 500, 0 }) });
            wants(part, true, true), UpdateStreaming(machine, p.state), wants(third, true, true), UpdateStreaming(machine, p.state), wants(part, true, false), UpdateStreaming(machine, p.state);
            Expect(in(*in(*p.info, u"NavigationPointList"), u"nextNavigationPoint") == &old, "also from the middle");
            walks.state.reset(), in(walks, u"MoveTarget") = &a;
            Expect(fails([&] { ForgetWays(machine, p.state, walks, level); }, "without a state"), "somebody without a state");
        }

        void Volumes()
        {
            Person& p = world();
            ScriptObject &pool = room(p, u"Engine.PhysicsVolume", { 0, 0, 0 }), &deep = room(p, u"Engine.PhysicsVolume", { 5, 0, 0 }), &far_ = room(p, u"Engine.PhysicsVolume", { 500, 0, 0 }), &wall = room(p, u"Engine.PhysicsVolume", {}), &plain = room(p, u"Engine.Volume", {}), &all = room(p, u"Engine.Volume", {});
            count(deep, u"Priority") = 5, real(deep, u"DamagePerSec") = 2, count(far_, u"Priority") = 9, yes(wall, u"bBlockActors") = true, count(wall, u"Priority") = 99, yes(all, u"bProcessAllActors") = true;
            ScriptObject &one = make(u"Engine.Actor"), &point = make(u"Engine.NavigationPoint");
            in(one, u"PhysicsVolume") = everywhere, yes(one, u"bCollideActors") = yes(plain, u"bCollideActors") = yes(pool, u"bCollideActors") = true;
            ScriptObject* const volumes[] = { &pool, nullptr, &deep, &far_, &wall, &plain, &all };
            EnterVolumes(machine, p.state, one, volumes);
            Expect(in(one, u"PhysicsVolume") == &deep, "the one that matters most of those that it is in");
            Expect(list(one, u"Touching").count == 2 && nth(one, u"Touching", 0) == &pool && nth(one, u"Touching", 1) == &plain && nth(pool, u"Touching", 0) == &one && list(all, u"Touching").count == 0, "it touches those that can be touched");
            EnterVolumes(machine, p.state, point, volumes);
            Expect(in(point, u"PhysicsVolume") == &deep && yes(point, u"bMayCausePain"), "a mark knows whether it hurts there");
            vector(point, u"Location") = { 0, 0, 0 }, count(pool, u"Priority") = 6, EnterVolumes(machine, p.state, point, volumes);
            Expect(in(point, u"PhysicsVolume") == &pool && !yes(point, u"bMayCausePain"), "or not");
            EnterVolumes(machine, p.state, plain, volumes);
            Expect(!in(plain, u"PhysicsVolume"), "a volume is in none");
        }

        // What begins with its level
        void Begins()
        {
            Person& p = world();
            const Around_ around = surroundings(p);
            in(*p.info, u"Game") = &make(u"SHGame.SHGameInfo");
            const auto begins = [&](ScriptObject& one) { BeginPlay(machine, p.state, one); };
            const auto saved = [&](ScriptObject& one, const char16_t* as) {
                for (int32_t i = 0; i < list(*around.saves, u"RegistredEntries").count; i++)
                    if (const Members entry = at(*around.saves, u"RegistredEntries", i); entry.Get<ScriptObject*>(u"Registrator") == &one)
                        return entry.Get<ScriptObject*>(u"Container") == kind(as);
                return false;
            };
            const auto offered = [&](ScriptObject& one) { bool found = false; for (int32_t i = 0; i < list(*around.lists, u"m_Interactions").count; i++) found |= nth(*around.lists, u"m_Interactions", i) == &one; return found; };

            // Places where something can be done
            const auto place = [&](const char16_t* entry, std::initializer_list<const char16_t*> parts, const char16_t* cls = u"SHGame.ActionPoint2") -> ScriptObject& {
                ScriptObject& one = make(cls);
                in(one, u"m_Entry") = entry ? &make(entry) : nullptr, yes(one, u"m_IsEnabled") = true;
                for (const char16_t* part : parts)
                    put(one, u"m_CompList", &make(part));
                return one;
            };
            ScriptObject& usual = place(u"SHGame.ActionPoint2Entry_None", { u"SHGame.ActionPoint2Component_Use", u"SHGame.ActionPoint2Component_Examine" });
            put(usual, u"m_InteractionPoints", nullptr), put(usual, u"m_InteractionPoints", &usual), put(usual, u"m_InteractionPoints", nullptr), begins(usual);
            Expect(yes(usual, u"m_IsInited") && yes(usual, u"m_Valid") && yes(usual, u"m_IsEnabled") && offered(usual) && saved(usual, u"SHGame.ActionPoint2SaveData") && list(usual, u"m_InteractionPoints").count == 1, "a place where something can be done");
            Expect(in(*in(usual, u"m_Entry"), u"m_ActionPoint") == &usual && in(*nth(usual, u"m_CompList", 1), u"m_Owner") == &usual && count(*nth(usual, u"m_CompList", 1), u"m_Index") == 1, "its parts know it");
            const auto works = [&](ScriptObject& one) { return begins(one), yes(one, u"m_Valid") && yes(one, u"m_IsEnabled") && offered(one); };
            Expect(!works(place(nullptr, { u"SHGame.ActionPoint2Component_Use" })) && !works(place(u"SHGame.ActionPoint2Entry_None", {})) && !works(place(u"SHGame.ActionPoint2Entry_None", { u"SHGame.ActionPoint2Component_HideSpot" })) && !works(place(u"SHGame.ActionPoint2Entry_None", { u"SHGame.ActionPoint2Component_Trajectory" })),
                   "a place that nobody can come to, where nothing can be done, or that does not fit");
            ScriptObject &line = place(u"SHGame.ActionPoint2Entry_Line", { u"SHGame.ActionPoint2Component_Use" }), &area = place(u"SHGame.ActionPoint2Entry_Volume", { u"SHGame.ActionPoint2Component_Use" });
            put(*in(line, u"m_Entry"), u"m_Nodes", &line), put(*in(line, u"m_Entry"), u"m_Nodes", nullptr), put(*in(line, u"m_Entry"), u"m_Nodes", &line);
            Expect(!works(line) && !works(area), "ways to it that are not complete");
            put(*in(line, u"m_Entry"), u"m_Nodes", &line), in(*in(area, u"m_Entry"), u"m_Volume") = &area, yes(line, u"m_IsEnabled") = yes(area, u"m_IsEnabled") = true;
            Expect(works(line) && works(area), "and those that are");
            ScriptObject& balance = place(u"SHGame.ActionPoint2Entry_None", { u"SHGame.ActionPoint2Component_Trajectory" }, u"SHGame.ActionPoint2_Trajectory");
            Expect(works(balance), "a way to balance on");

            // Others
            ScriptObject& radio_goal = make(u"SHGame.WalkieTalkieTarget");
            begins(radio_goal);
            Expect(yes(radio_goal, u"m_IsInited") && saved(radio_goal, u"SHGame.EntityBaseSaveData") && !yes(radio_goal, u"m_IsEnabled"), "something that a radio finds");
            ScriptObject &trigger = make(u"SHGame.SHTriggerVolume"), &hurts = make(u"SHGame.SHDamageVolume");
            yes(trigger, u"m_Enabled") = yes(trigger, u"m_OfferUse") = yes(hurts, u"bCollideActors") = true, begins(trigger), begins(hurts);
            Expect(yes(trigger, u"bCollideActors") && offered(trigger) && !yes(hurts, u"bCollideActors") && byte(hurts, u"CollisionType") == 3 && saved(hurts, u"SHGame.SHDamageVolumeSaveData"), "areas that notice who comes, if they are on");
            ScriptObject &marks = make(u"SHGame.SHUVLightActor"), &decal = *(in(marks, u"Decal") = &make(u"Engine.DecalComponent"));
            real(marks, u"UVLightIntensity") = 3, begins(marks);
            Expect(real(marks, u"UVLightIntensity") == 0, "marks that only a special lamp shows");
            in(decal, u"DecalMaterial") = &make(u"Engine.MaterialInstanceConstant"), begins(marks);
            Expect(list(*in(decal, u"DecalMaterial"), u"ScalarParameterValues").count == 1, "whose material knows it");
            in(marks, u"Decal") = nullptr;
            Expect(fails([&] { begins(marks); }, "without a picture"), "marks without a mark");
            ScriptObject &falls_down = make(u"Engine.Actor"), &rolls = make(u"Engine.Actor");
            byte(rolls, u"Physics") = 10, BeforePlay(machine, p.state, rolls), BeforePlay(machine, p.state, falls_down);
            Expect(byte(rolls, u"TickGroup") == 2 && byte(falls_down, u"TickGroup") == 0, "what solid bodies move has its turn after them");
            yes(falls_down, u"bDeleteMe") = true, byte(falls_down, u"Physics") = 10, BeforePlay(machine, p.state, falls_down), begins(falls_down);
            Expect(byte(falls_down, u"TickGroup") == 0, "but not who is gone");

            // One that glows
            ScriptObject &glows = place(u"SHGame.ActionPoint2Entry_None", { u"SHGame.ActionPoint2Component_Use" }), &shown_ = make(u"Engine.Actor"), &lamp = make(u"Engine.SkeletalMeshComponent");
            put(shown_, u"Components", &lamp), put(glows, u"m_Act4Effects", nullptr), put(glows, u"m_Act4Effects", &shown_), begins(glows);
            Expect(yes(glows, u"m_Reg4Effects") && at(*around.glows, u"m_Actors", 0).Get<ScriptObject*>(u"m_Actor") == &glows, "a place can make something glow");
            DisableEntity(machine, p.state, glows);
            Expect(!yes(glows, u"m_Reg4Effects") && list(*around.glows, u"m_Actors").count == 0 && !offered(glows), "until it is off");

            ScriptObject &smoke = make(u"Engine.Emitter"), &particles = *(in(smoke, u"ParticleSystemComponent") = &make(u"Engine.ParticleSystemComponent"));
            begins(smoke);
            const bool usual_turn = byte(particles, u"TickGroup") == 0;
            yes(smoke, u"bPostUpdateTickGroup") = true, begins(smoke);
            Expect(usual_turn && byte(particles, u"TickGroup") == 3, "smoke that comes last");

            ScriptObject &camera = make(u"SHGame.SHCameraActor"), &with = make(u"Engine.Actor");
            vector(camera, u"Location") = { 10, 20, 30 }, Field<Rotator>(machine, camera, u"Rotation").yaw = 100, real(camera, u"FOVAngle") = 70, vector(camera, u"InputTranslation").x = 1, begins(camera);
            const Members seen = Inside(machine, camera, u"CachedPOV");
            Expect(seen.Get<Vector>(u"Location") == Vector{ 10, 20, 30 } && seen.Get<Rotator>(u"Rotation").yaw == 100 && seen.Get<float>(u"FOV") == 70 && Field<Rotator>(machine, camera, u"InitRotation").yaw == 100 && vector(camera, u"InputTranslation").x == 0, "a camera knows where it was");
            in(camera, u"ControlledActor") = &with, vector(with, u"Location") = { 10, 0, 0 }, Field<Rotator>(machine, with, u"Rotation").yaw = 16384, real(with, u"DrawScale") = 1, vector(with, u"DrawScale3D") = { 1, 1, 1 }, begins(camera);
            Expect(Near(vector(camera, u"LocalOffsetToControlledActor"), { 20, 0, 30 }), "and where from somebody it goes with");

            // Things to take
            const auto stack = [&](bool valid, bool easy) -> ScriptObject& {
                ScriptObject& one = make(u"SHGame.SHPickupStack_Weapon");
                Field<Matrix>(machine, *(in(one, u"m_Model") = &make(u"Engine.SkeletalMeshComponent")), u"LocalToWorld") = Matrix::FromRotationAndOrigin({}, { 1, 2, 3 });
                put(one, u"m_IntPoints", nullptr), put(one, u"m_IntPoints", &camera), yes(one, u"m_Valid") = valid, count(one, u"m_NextIndex") = 4;
                for (const char16_t* hard : { u"m_On1Easy", u"m_On2Normal", u"m_On3Hard" })
                    Inside(machine, one, u"m_SpawnDifficulty").Get<bool>(hard) = easy;
                return begins(one), one;
            };
            ScriptObject &full = stack(true, true), &empty = stack(false, true), &hard = stack(true, false);
            const ScriptArray& points = list(full, u"m_TarPoints");
            Expect(points.count == 2 && reinterpret_cast<const Vector*>(points.data)[0] == Vector{ 1, 2, 3 } && reinterpret_cast<const Vector*>(points.data)[1] == Vector{ 10, 20, 30 } && offered(full) && count(full, u"m_NextIndex") == 0, "a heap of weapons that one can take from two places");
            Expect(!offered(empty) && !offered(hard) && !yes(hard, u"m_Valid"), "one that is not right, or not for this difficulty");
            begins(full);
            Expect(points.count == 2, "it begins once");
            ScriptObject &here = make(u"SHGame.SHPickupFactory_Ammo"), &off = make(u"SHGame.SHPickupFactory_Ammo"), &wrong_ = make(u"SHGame.SHPickupFactory_Ammo"), &page = make(u"SHGame.SHPickupFactory_Mystery");
            for (ScriptObject* one : { &here, &off, &page })
                yes(*one, u"m_Valid") = true, byte(*one, u"m_SpawnEvent") = 1;
            yes(here, u"m_Enabled") = yes(page, u"m_Enabled") = true, begins(here), begins(off), begins(wrong_);
            Expect(offered(here) && saved(here, u"SHGame.SHPickupFactorySaveData") && saved(off, u"SHGame.SHPickupFactorySaveData") && !offered(wrong_) && !saved(wrong_, u"SHGame.SHPickupFactorySaveData"), "places where something lies");
            Expect(fails([&] { begins(page); }, "a mystery"), "the page of a mystery is not written");

            ScriptObject &goal = make(u"SHGame.SHObjective");
            begins(goal);
            Expect(yes(goal, u"m_IsInited"), "a goal that is on no map");
            ScriptObject &still = make(u"SHGame.SHSkeletalMeshActor"), &rain = make(u"SHGame.SHDynamicRainSound"), &double_ = make(u"SHGame.PlayerSkeletalMeshActor"), &light = *(in(double_, u"LightEnvironment") = &make(u"Engine.DynamicLightEnvironmentComponent"));
            Expect(!fails([&] { begins(still), begins(rain); }, ""), "a thing without animations, and a sound that nobody started");
            begins(double_);
            const bool dark = !yes(double_, u"bUserEvironmentSettings");
            yes(light, u"bEnabled") = true, begins(double_);
            Expect(dark && yes(double_, u"bUserEvironmentSettings"), "somebody who plays the player keeps the light");

            // Something to smash
            ScriptObject &old = make(u"SHGame.SmashableActor"), &crate = make(u"SHGame.SmashableActor");
            begins(old);
            Expect(!saved(old, u"SHGame.SmashableActorSaveData"), "one that is too old");
            byte(crate, u"Version") = 1;
            Expect(fails([&] { begins(crate); }, "without a part"), "one without a mesh");
            ScriptObject& mesh = *(in(crate, u"SkeletalMeshComponent") = &make(u"Engine.SkeletalMeshComponent"));
            begins(crate);
            Expect(saved(crate, u"SHGame.SmashableActorSaveData") && byte(crate, u"State") == 0, "one without animations");
            in(mesh, u"Animations") = &make(u"Engine.AnimNode");
            Expect(fails([&] { begins(crate); }, "have not begun"), "one whose animations have not begun");
            ScriptObject &plays_ = make(u"Engine.AnimNodeSequence"), &shows = make(u"Engine.AnimSequence");
            put(mesh, u"AnimTickArray", in(mesh, u"Animations")), put(mesh, u"AnimTickArray", &plays_), begins(crate);
            Expect(byte(crate, u"State") == 1 && count(crate, u"NotifiesCount") == 0, "one whose animation is not there");
            in(plays_, u"AnimSeq") = &shows;
            for (const auto& [cls, time] : { std::pair{ u"SHGame.AnimNotifyEntityBase", 0.5f }, std::pair{ u"SHGame.SHAnimNotify_Pawn", 0.6f }, std::pair{ u"SHGame.AnimNotifyEntityBase", 0.7f } })
            {
                const Members note = more(shows, u"Notifies");
                note.Get<ScriptObject*>(u"Notify") = &make(cls), note.Get<float>(u"Time") = time;
            }
            for (int i = 0; i < 5; i++)
                put(crate, u"SmashSteps", nullptr);
            begins(crate);
            Expect(count(crate, u"NotifiesCount") == 2 && count(crate, u"SmashStepsCount") == 2 && list(crate, u"AnimNotifies").count == 2 && at(crate, u"AnimNotifies", 1).Get<float>(u"Time") == 0.7f && in(crate, u"CollisionComponent") == &mesh, "one that breaks in two steps");

            // Special ones
            Expect(fails([&] { begins(monster_()); }, "special actor"), "people begin otherwise");
            Expect(fails([&] { BeforePlay(machine, p.state, monster_()); }, "special actor"), "from the beginning");
            in(*p.info, u"Game") = nullptr;
            Expect(fails([&] { begins(usual); }, "without the game"), "they need the game around them");
        }

        // Rarer things that begin with their level
        void OthersBegin()
        {
            Person& p = world();
            const Around_ around = surroundings(p);
            ScriptObject& game = *(in(*p.info, u"Game") = &make(u"SHGame.SHGameInfo"));
            const auto begins = [&](ScriptObject& one) -> ScriptObject& { return BeginPlay(machine, p.state, one), one; };
            const auto saved = [&](ScriptObject& one, const char16_t* as) {
                for (int32_t i = 0; i < list(*around.saves, u"RegistredEntries").count; i++)
                    if (const Members entry = at(*around.saves, u"RegistredEntries", i); entry.Get<ScriptObject*>(u"Registrator") == &one)
                        return entry.Get<ScriptObject*>(u"Container") == kind(as);
                return false;
            };

            // A place that needs something, and one to hide in
            const auto place = [&](const char16_t* cls, const char16_t* part) -> ScriptObject& {
                ScriptObject& one = make(cls);
                return in(one, u"m_Entry") = &make(u"SHGame.ActionPoint2Entry_None"), put(one, u"m_CompList", &make(part)), one;
            };
            const auto needs = [&](std::initializer_list<const char16_t*> items) {
                ScriptObject& one = place(u"SHGame.ActionPoint2", u"SHGame.ActionPoint2Component_UseItem");
                const Members set = more(*nth(one, u"m_CompList", 0), u"m_ItemSets");
                ScriptArray& all = set.Get<ScriptArray>(u"m_Items");
                InsertInArray(set.ElementOf(u"m_Items"), all, 0, int32_t(items.size()));
                std::copy(items.begin(), items.end(), reinterpret_cast<std::u16string*>(all.data));
                return yes(begins(one), u"m_Valid");
            };
            Expect(needs({ u"KEY", u"AXE" }) && !needs({}) && !needs({ u"KEY", u"" }), "a place that needs something says what");
            const auto hides = [&](bool whole, bool pulls) {
                ScriptObject& one = place(u"SHGame.ActionPoint2_HideSpot", u"SHGame.ActionPoint2Component_HideSpot");
                const Members way = more(one, u"m_DataHide");
                for (const char16_t* each : { u"m_AnimEnter", u"m_AnimIdle", u"m_AnimLeave", u"m_AnimTakeOut" })
                    way.Get<ScriptName>(each) = name(u"usual");
                if (!whole)
                    way.Get<ScriptName>(u"m_AnimLeave") = {};
                const Members out = more(one, u"m_DataPull");
                if (pulls)
                    out.Get<ScriptName>(u"m_AnimTakeOut") = name(u"usual");
                return yes(begins(one), u"m_Valid");
            };
            machine.ClearWarnings();
            Expect(hides(true, true) && machine.Warnings().empty() && !hides(false, true) && !hides(true, false) && machine.Warnings().size() == 2, "a place to hide needs all of its animations"), machine.ClearWarnings();

            // The older kind of place
            ScriptObject &old = make(u"SHGame.ActionPoint"), &cupboard = make(u"SHGame.Hidespot"), &rail = make(u"SHGame.ActionPointMoveOnTrajectory");
            ScriptObject &looks = make(u"SHGame.OfferExamine"), &opens = make(u"SHGame.OfferInventoryOpen"), &hides_in = make(u"SHGame.OfferInteractionHidespot"), &balances = make(u"SHGame.OfferTrajectory");
            in(cupboard, u"m_InteractionEntry") = in(rail, u"m_InteractionEntry") = &old, in(cupboard, u"Intruder") = &old;
            for (ScriptObject* one : { &looks, &hides_in, &balances, &opens, static_cast<ScriptObject*>(nullptr) })
                for (ScriptObject* where : { &old, &cupboard, &rail })
                    put(*where, u"m_OfferInteractions", one);
            put(old, u"InteractionPoints", nullptr), put(old, u"InteractionPoints", &rail), begins(old);
            Expect(machine.Warnings().size() == 1 && saved(old, u"SHGame.ActionPointSaveData") && list(old, u"m_OfferInteractions").count == 2 && nth(old, u"m_OfferInteractions", 0) == &looks && in(opens, u"m_ActionPoint") == &old && list(old, u"InteractionPoints").count == 1,
                   "an older place keeps what one can do there"), machine.ClearWarnings();
            begins(cupboard);
            const bool there = in(hides_in, u"HSpot") == &cupboard;
            begins(rail);
            Expect(list(cupboard, u"m_OfferInteractions").count == 3 && there && !in(cupboard, u"Intruder") && list(rail, u"m_OfferInteractions").count == 3 && in(balances, u"m_Trajectory") == &rail && machine.Warnings().empty(), "also to hide, or to balance");
            ScriptObject &lamp = make(u"Engine.Actor"), &bulb = make(u"Engine.SkeletalMeshComponent");
            put(lamp, u"Components", &bulb), put(rail, u"m_XActors", &lamp), begins(rail);
            Expect(yes(rail, u"m_Reg4Effects") && at(*around.glows, u"m_Actors", 0).Get<ScriptObject*>(u"m_Actor") == &rail, "and something glows there");
            p.state.touched = nullptr;
            Expect(fails([&] { begins(rail); }, "what makes it glow"), "with what makes it glow"), p.state.touched = around.glows;

            // Glass
            const auto shape = [&]() -> ScriptObject* { ScriptObject& one = make(u"Engine.StaticMesh"); return p.state.meshes[&one].can_be_drawn = true, &one; };
            const auto pane = [&](int32_t holds) -> ScriptObject& {
                ScriptObject& one = make(u"SHGame.BreakableGlass");
                count(one, u"m_Durability") = holds, Inside(machine, one, u"m_Assets").Get<ScriptObject*>(u"m_MeshNormal") = shape();
                return one;
            };
            ScriptObject& broken = begins(pane(-1));
            Expect(saved(broken, u"SHGame.BreakableGlassSaveData") && !in(broken, u"m_Mesh"), "glass may be broken already");
            Inside(machine, broken, u"m_Assets").Get<ScriptObject*>(u"m_MeshBroken") = shape(), ShowGlass(machine, p.state, broken);
            Expect(in(broken, u"m_Mesh") && in(*in(broken, u"m_Mesh"), u"StaticMesh") == Inside(machine, broken, u"m_Assets").Get<ScriptObject*>(u"m_MeshBroken") && byte(broken, u"CollisionType") == 0, "then its pieces are seen");

            // A plane of fog
            ScriptObject &fog = make(u"SHGame.PlaneVolumeFogActor"), &plane = *(in(fog, u"FogPlane") = &make(u"Engine.StaticMeshComponent")), &material = make(u"Engine.Material");
            put(plane, u"Materials", &material), vector(fog, u"FogColor") = { 0.1f, 0.2f, 0.3f }, real(fog, u"DepthBlend") = 7, real(fog, u"FogStrength") = 3, begins(fog);
            ScriptObject* const own = nth(plane, u"Materials", 0);
            Expect(own != &material && in(*own, u"Parent") == &material && list(*own, u"ScalarParameterValues").count == 3 && at(*own, u"ScalarParameterValues", 1).Get<float>(u"ParameterValue") == -7 && list(*own, u"VectorParameterValues").count == 1, "a plane of fog has a material of its own");
            real(fog, u"DepthBlend") = 9, begins(fog);
            Expect(nth(plane, u"Materials", 0) == own && at(*own, u"ScalarParameterValues", 1).Get<float>(u"ParameterValue") == -9 && list(*own, u"ScalarParameterValues").count == 3, "once");

            // Goals
            ScriptObject &goal = make(u"SHGame.SHObjective"), &shelf = *(in(game, u"BookCase") = &make(u"SHGame.Shelf")), &diary = make(u"SHGame.DiaryBook"), &page = make(u"SHGame.Objectives");
            in(goal, u"m_MapComponent") = &make(u"Engine.StaticMeshComponent"), Inside(machine, goal, u"Record").Get<ScriptName>(u"TitleId") = name(u"Escape");
            begins(goal);
            Expect(list(page, u"Objectives").count == 0, "a goal needs the diary");
            put(shelf, u"Books", &diary), named(diary, u"Identifier") = name(u"Diary"), put(diary, u"Contents", &page), named(page, u"Identifier") = name(u"Objectives");
            for (const auto& [which, how] : { std::pair{ u"Other.", 2 }, std::pair{ u"Escape", 1 } })
            {
                const Members known = more(page, u"Records");
                known.Get<ScriptName>(u"TitleId") = name(which), known.Get<uint8_t>(u"State") = uint8_t(how);
            }
            begins(goal), begins(goal);
            const auto state = [&]() -> uint8_t& { return Inside(machine, goal, u"Record").Get<uint8_t>(u"State"); };
            const bool as_known = state() == 1;
            at(page, u"Records", 1).Get<uint8_t>(u"State") = 3, begins(goal);
            Expect(list(page, u"Objectives").count == 1 && nth(page, u"Objectives", 0) == &goal && as_known && state() == 1, "which knows how far one is");

            ScriptObject &radio = begins(make(u"SHGame.Radio")), &button = make(u"SHGame.SHTrigger");
            yes(button, u"m_OfferUse") = true, begins(button);
            bool offered = false;
            for (int32_t i = 0; i < list(*around.lists, u"m_Interactions").count; i++)
                offered |= nth(*around.lists, u"m_Interactions", i) == &button;
            Expect(saved(radio, u"SHGame.RadioSaveData") && offered, "a radio, and something to touch");
        }

        void Steps_()
        {
            Person& p = world();
            ScriptObject &film = make(u"Engine.SeqAct_Interp"), &actor = make(u"Engine.Actor"), &graph = make(u"Engine.Sequence");
            put(film, u"LatentActors", nullptr), put(film, u"LatentActors", &actor), put(actor, u"LatentActions", &film), put(actor, u"LatentActions", &graph), put(actor, u"LatentActions", &film);
            ScriptObject &sound = make(u"Engine.SeqAct_PlaySound"), &people = make(u"SHGame.SeqAct_AIPawnFactory");
            put(graph, u"SequenceObjects", &sound), put(graph, u"SequenceObjects", &people);
            put(graph, u"SequenceObjects", nullptr), put(graph, u"SequenceObjects", &film), put(graph, u"SequenceObjects", &make(u"Engine.SequenceOp"));
            StepGoes(machine, p.state, graph);
            Expect(list(actor, u"LatentActions").count == 1 && nth(actor, u"LatentActions", 0) == &graph, "a film that goes with its level holds nobody any more");
        }

        // What those who keep lists forget when a level goes
        void Forgotten()
        {
            Person& p = world();
            const Around_ around = surroundings(p);
            ScriptObject &part = loaded(p), &level = *level_of(p, part).object, &lies = inside(level, make(u"SHGame.SHPickupFactory_Ammo")), &stays = make(u"SHGame.SHPickupFactory_Ammo"), &places = make(u"SHGame.Places"), &noises = make(u"SHGame.Noises"), &falls = make(u"SHGame.SHPhysEffectsManager");
            p.state.pickups = &places, p.state.noises = &noises, p.state.impacts = &falls;
            wants(part, true, true), UpdateStreaming(machine, p.state);
            for (ScriptObject* one : { &lies, &stays })
            {
                more(*around.glows, u"m_Actors").Get<ScriptObject*>(u"m_Actor") = one, more(places, u"m_SpawnRecords").Get<ScriptObject*>(u"m_Factory") = one;
                more(noises, u"m_Records").Get<ScriptObject*>(u"m_Actor") = one, more(falls, u"m_Records").Get<ScriptObject*>(u"m_Actor") = one;
            }
            const auto one_left = [&](ScriptObject& o, const char16_t* all, const char16_t* who) { return list(o, all).count == 1 && at(o, all, 0).Get<ScriptObject*>(who) == &stays; };
            for (int i = 0; i < 2; i++)
            {
                wants(part, true, false), UpdateStreaming(machine, p.state);
                Expect(one_left(*around.glows, u"m_Actors", u"m_Actor") && one_left(places, u"m_SpawnRecords", u"m_Factory") && one_left(noises, u"m_Records", u"m_Actor") && one_left(falls, u"m_Records", u"m_Actor"), "nobody remembers what was in it");
                Expect(list(places, u"m_RemovedLevels").count == 1 && real(places, u"m_TimeToGroundCheck") == 0.1f, "but that it went, once");
                wants(part, true, true), UpdateStreaming(machine, p.state);
            }
        }

        void Run() { Volumes(), Shown(), Ways(), Comes(), Slowly(), Asked(), Refuses(), Begins(), OthersBegin(), Steps_(), Forgotten(); }
    };
}

int main() { return RunTest<Streaming>(); }
