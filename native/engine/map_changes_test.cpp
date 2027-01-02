// The way from map to map and from chapter to chapter, with levels made here (no game data). The comparison with the original is
// native/parity/map_changes_parity.inl.

#include "things_people.h"

#include "chapters.h"
#include "game_begins.h"
#include "level_steps.h"
#include "map_changes.h"
#include "saved_games.h"
#include "sequences.h"
#include "settings_files.h"

#include <array>

namespace
{
    // The file of a map: a world with one level, in which there are the world's own actor and one other
    std::vector<uint8_t> Town()
    {
        using namespace TestPackage;
        Maker m;
        const int32_t anything = m.Import("Engine", "Object"), info = m.Import("Engine", "WorldInfo"), actor = m.Import("Engine", "Actor"), sequence = m.Import("Engine", "Sequence");
        const int32_t world = m.AddOf(anything, "TheWorld", 0), level = m.AddOf(anything, "PersistentLevel", world);
        const auto plain = [&](int32_t cls, const char* name, int32_t outer) {
            const int32_t o = m.AddOf(cls, name, outer);
            return m.Data(o).U32(0), m.PutName(m.Data(o), "None"), o;
        };
        const int32_t own = plain(info, "WorldInfo_0", level), post = plain(actor, "Post", level), graph = plain(sequence, "Main_Sequence", level);
        m.Data(world).U32(0), m.PutName(m.Data(world), "None");
        Bytes& b = m.Data(level);
        const auto none = [&](int count) {
            for (int i = 0; i < count; i++)
                b.U32(0);
        };
        const auto list = [&](std::initializer_list<int32_t> all) {
            b.U32(uint32_t(all.size()));
            for (const int32_t one : all)
                b.U32(uint32_t(one));
        };
        none(1), m.PutName(b, "None");
        b.U32(uint32_t(level)), list({ own, 0, post });
        none(4), none(1), none(2);           // its address
        none(1), none(1), list({ graph });   // no walls
        none(1), none(1);                    // no pictures
        b.U32(1), none(1), none(1), none(1); // no shapes
        none(1), none(1), none(2), none(1), none(1), none(1);
        none(6), none(1), none(1);           // no marks, and no light
        for (int i = 0; i < 64; i++)
            b.U8(0);
        return m.Finish();
    }
    ScriptProgram& WithTown(ScriptProgram& program)
    {
        std::string error;
        auto package = Package::Parse(Town(), error);
        if (!package || !program.Add(u"Town", std::move(*package), error))
            throw ScriptError(error);
        return program;
    }

    struct Maps : Things
    {
        explicit Maps(ScriptProgram& given) : Things(WithTown(given))
        {
            machine.Register(u"Engine.GameInfo.KindOfGame", [this](NativeCall& c) { c.Return(kind(u"SHGame.SHGameInfo")); });
            machine.Register(u"Engine.GameInfo.Inits", [](NativeCall&) {});
            machine.Register(u"Engine.GameInfo.LetsIn", [this](NativeCall& c) { c.Return(newcomer); });
            machine.Register(u"Engine.GameInfo.IsIn", [](NativeCall&) {});
            for (const char16_t* one : { u"Hears", u"Sees", u"IsPlayed" })
                machine.Register(std::u16string(u"Engine.PlayerController.") + one, [](NativeCall&) {});
            machine.Register(u"Engine.LocalPlayer.NameOfPlayer", [](NativeCall& c) { c.Return(std::u16string()); });
            machine.Register(u"Engine.LocalPlayer.NumberOfPlayer", [](NativeCall& c) { c.Return(std::array<int32_t, 2>{}); });
            machine.Register(u"SHGame.SHPlayerController.SetPause2", [](NativeCall&) {});
            machine.Register(u"SHGame.SHPlayerController.IsReady", [](NativeCall&) {});
        }

        std::unique_ptr<Holder> kept;
        ScriptObject *newcomer = nullptr, *local = nullptr, *player = nullptr, *game = nullptr;
        int cleaned = 0, waited = 0;
        auto text(ScriptObject& o, const char16_t* n) -> std::u16string& { return Field<std::u16string>(machine, o, n); }
        auto nth(ScriptObject& o, const char16_t* n, int32_t i) -> ScriptObject* { return i < list(o, n).count ? slot_of(o, n, i) : nullptr; }
        auto names(ScriptObject& o, const char16_t* n)
        {
            const ScriptArray& all = list(o, n);
            const auto* const first = reinterpret_cast<const ScriptName*>(all.data);
            return std::vector<ScriptName>(first, first + all.count);
        }
        auto town() -> Person&
        {
            of_kind = u"SHGame.SHPawn";
            kept = std::make_unique<Holder>(holder());
            Person& p = world_of(*kept);
            ScriptObject& engine = *(p.state.engine = &make(u"Engine.GameEngine"));
            p.state.world = p.info, p.state.transient = &make(u"Engine.Object"), in(engine, u"SubsystemManager") = &make(u"OurEngine.SubsystemManager"), in(engine, u"GameViewport") = &make(u"Engine.GameViewportClient");
            local = &make(u"Engine.LocalPlayer"), player = in(*local, u"Actor") = &make(u"SHGame.SHPlayerController"), game = in(*p.info, u"Game") = &make(u"SHGame.SHGameInfo");
            put(engine, u"GamePlayers", local), in(*player, u"Player") = local, in(*player, u"WorldInfo") = in(*game, u"WorldInfo") = p.info, in(*p.info, u"ControllerList") = player;
            in(*p.info, u"PhysicsVolume") = &make(u"Engine.PhysicsVolume"), yes(engine, u"bUseBackgroundLevelStreaming") = true;
            for (ScriptObject* one : { game, player, p.person })
                p.state.levels[0].actors.push_back(one);
            p.state.levels[0].graphs = { &make(u"Engine.Sequence") };
            p.state.clean = [this](bool) { cleaned++; }, p.state.load_now = [this](float) { waited++; };
            return p;
        }
        template <class T = bool> T ask(ScriptObject& who, const char16_t* what)
        {
            T answer{};
            std::byte block[8]{};
            machine.Call(who, *machine.FindFunction(who, name(what)), block, reinterpret_cast<std::byte*>(&answer));
            return answer;
        }
        auto event(ScriptObject& graph, const char16_t* cls) -> ScriptObject&
        {
            ScriptObject& one = make(cls);
            yes(one, u"bEnabled") = true, count(one, u"MaxTriggerCount") = 0, in(one, u"ParentSequence") = &graph, put(graph, u"SequenceObjects", &one);
            for (int i = 0; i < 2; i++)
                more(one, u"OutputLinks");
            return one;
        }
        auto happened(ScriptObject& one) { return count(one, u"TriggerCount"); }

        // What the steps of a level hear
        void Tells()
        {
            Person& p = town();
            RegisterMapChanges(machine, p.state);
            ScriptObject &graph = *p.state.levels[0].graphs[0], &below = make(u"Engine.Sequence");
            yes(*p.info, u"bBegunPlay") = yes(graph, u"bEnabled") = yes(below, u"bEnabled") = true, in(below, u"ParentSequence") = &graph, put(graph, u"NestedSequences", &below), put(graph, u"SequenceObjects", nullptr), p.state.levels[0].graphs.push_back(nullptr);
            ScriptObject &starts = event(graph, u"Engine.SeqEvent_LevelStartup"), &begins = event(graph, u"Engine.SeqEvent_LevelBeginning"), &loaded = event(graph, u"Engine.SeqEvent_LevelLoaded"), &inner = event(below, u"Engine.SeqEvent_LevelBeginning");
            machine.Tell(*p.info, u"NotifyMatchStarted", true, false, false);
            Expect(happened(starts) == 1 && !happened(begins) && !happened(inner) && !happened(loaded), "a level that is there for the first time");
            const Members out = at(loaded, u"OutputLinks", 1);
            ScriptArray& links = out.Get<ScriptArray>(u"Links");
            InsertInArray(out.ElementOf(u"Links"), links, 0, 1), out.InList(u"Links", 0).Get<ScriptObject*>(u"LinkedOp") = &make(u"Engine.SequenceOp");
            machine.Tell(*p.info, u"NotifyMatchStarted", false, true, false);
            Expect(happened(starts) == 1 && happened(begins) == 1 && happened(inner) == 1 && happened(loaded) == 1, "one that begins, with the graphs in its graph");
        }

        // Another lasting level is prepared
        void Prepares()
        {
            Person& p = town();
            EngineState& s = p.state;
            RegisterMapChanges(machine, s);
            ScriptObject &engine = *s.engine, &info = *p.info;
            std::vector<std::u16string> asked;
            std::function<void(ScriptObject*)> comes;
            const auto prepare = [&](std::initializer_list<const char16_t*> levels) {
                const ScriptFunction& f = *machine.FindFunction(info, name(u"PrepareMapChange"));
                machine.Event(info, f, [&](std::byte* block) {
                    ScriptArray& given = *reinterpret_cast<ScriptArray*>(block + f.parameters.at(0)->offset);
                    InsertInArray(*f.parameters[0]->element, given, 0, int32_t(levels.size()));
                    std::ranges::transform(levels, reinterpret_cast<ScriptName*>(given.data), [&](const char16_t* one) { return name(one); });
                });
            };
            const auto wrong = [&]() -> std::u16string& { return text(engine, u"PendingMapChangeFailureDescription"); };
            Expect(fails([&] { prepare({ u"Town" }); }, "reading"), "nobody reads levels"), CancelMapChange_(s);
            s.load_package = [&](const std::u16string& package, const std::function<void(ScriptObject*)>& then) { asked.push_back(package), comes = then; };
            Expect(!CommitMapChange(machine, s) && wrong() == u"No map change is being prepared" && !ask(info, u"IsPreparingMapChange") && !ask(info, u"IsMapChangeReady"), "nothing is prepared");
            machine.Tell(info, u"CommitMapChange"), Expect(!yes(engine, u"bShouldCommitPendingMapChange"), "so nothing is to come");
            s.has_package = [](const std::u16string& package) { return package == u"Town_LOC"; };
            prepare({ u"Town" });
            Expect(asked == std::vector<std::u16string>{ u"Town_LOC", u"Town" } && names(info, u"PreparingLevelNames") == std::vector{ name(u"Town") } && ask(info, u"IsPreparingMapChange") && !ask(info, u"IsMapChangeReady"), "a level is read, and what is spoken in it");
            Expect(!CommitMapChange(machine, s) && wrong() == u"Map change is not ready yet", "it cannot come yet");
            prepare({ u"Village" }), Expect(asked.size() == 2 && wrong() == u"Current map change still in progress", "one at a time");
            comes(world.Find(u"Town.TheWorld"));
            Expect(ask(info, u"IsMapChangeReady") && nth(engine, u"LoadedLevelsForPendingMapChange", 0) == world.Find(u"Town.TheWorld.PersistentLevel") && s.hidden_levels.size() == 1 && s.hidden_levels[0].actors.size() == 3, "it is there");
            machine.Tell(info, u"CommitMapChange"), Expect(yes(engine, u"bShouldCommitPendingMapChange"), "and comes at the end of the engine's turn");
            machine.Tell(info, u"CancelPendingMapChange");
            Expect(!ask(info, u"IsPreparingMapChange") && !yes(engine, u"bShouldCommitPendingMapChange") && names(info, u"PreparingLevelNames").empty(), "or it does not");
            prepare({ u"Village" }), comes(&info);
            Expect(wrong() == u"Couldn't find level in package Village" && ask(info, u"IsMapChangeReady") && !nth(engine, u"LoadedLevelsForPendingMapChange", 0), "a package without a level");
            Expect(fails([&] { CommitMapChange(machine, s); }, ""), "is none that can be played");
        }
        void CancelMapChange_(EngineState& s) { machine.Tell(*s.world, u"CancelPendingMapChange"); }

        // It takes the place of the one before
        void Changes()
        {
            Person& p = town();
            EngineState& s = p.state;
            ScriptObject &engine = *s.engine, &info = *p.info, &next = *world.Find(u"Town.TheWorld.PersistentLevel"), &its = *world.Find(u"Town.TheWorld.PersistentLevel.WorldInfo_0");
            ScriptObject &old = make(u"Engine.LevelStreamingKismet"), &street = make(u"Engine.LevelStreamingKismet");
            named(old, u"PackageName") = name(u"Forest"), put(info, u"StreamingLevels", &old), put(info, u"StreamingLevels", nullptr);
            list(its, u"StreamingLevels").count = 0, named(street, u"PackageName") = name(u"Street"), put(its, u"StreamingLevels", &street);
            const Members change = more(engine, u"PendingLevelStreamingStatusUpdates");
            change.Get<ScriptName>(u"PackageName") = name(u"Street"), change.Get<bool>(u"bShouldBeLoaded") = true;
            ScriptObject& passes = thing(p, u"Engine.Actor", {}, 5, 30);
            in(passes, u"Outer") = s.levels[0].object, yes(passes, u"bKillDuringLevelTransition") = true, s.levels[0].actors.push_back(&passes);
            std::vector<bool> silent;
            s.saved.silence = [&](bool interface_too) { silent.push_back(interface_too); };
            std::vector<std::u16string> levels;
            s.load_level = [&](const std::u16string& package) { levels.push_back(package); };
            s.load_package = [&](const std::u16string&, const std::function<void(ScriptObject*)>& then) { then(world.Find(u"Town.TheWorld")); };
            yes(engine, u"bAsyncChapterLoads") = false;
            const Members to = Inside(machine, *game, u"m_ChapterTransitionData");
            to.Get<std::u16string>(u"m_Chapter") = u"Town", s.game_was_loaded = true;
            Expect(PresentMap(machine, s) == PackageOf(machine, s.levels[0].object), "at first there is the world's own level");

            std::u16string error;
            Expect(LoadChapter(machine, s, u"town", error) && error.empty(), "a chapter is loaded");
            ScriptObject* const part = nth(info, u"StreamingLevels", nth(info, u"StreamingLevels", 0) ? 0 : 1);
            Expect(part && program.IsA(part->type->id, program.Find(u"Engine.LevelStreamingPersistent")) && in(*part, u"LoadedLevel") == &next && yes(*part, u"bIsVisible") && PresentMap(machine, s) == u"Town", "its level is the lasting one");
            Expect(s.levels.size() == 2 && s.levels[1].object == &next && named(info, u"CommittedPersistentLevelName") == name(u"Town"), "in the same world");
            Expect(yes(street, u"bShouldBeLoaded") && !yes(street, u"bShouldBeVisible") && levels == std::vector<std::u16string>{ u"Street" } && !list(engine, u"PendingLevelStreamingStatusUpdates").count, "with the parts that it asks for");
            const ScriptArray& parts = list(info, u"StreamingLevels");
            Expect(std::none_of(reinterpret_cast<ScriptObject**>(parts.data), reinterpret_cast<ScriptObject**>(parts.data) + parts.count, [&](ScriptObject* one) { return one == &old; }) && yes(passes, u"bDeleteMe"), "what belonged to the one before is gone");
            Expect(silent == std::vector<bool>{ false } && cleaned == 3 && waited > 0 && s.areas_wait == 3, "nothing is heard of it any more");
            Expect(names(engine, u"LevelsToLoadForPendingMapChange").empty() && !list(engine, u"LoadedLevelsForPendingMapChange").count && names(info, u"PreparingLevelNames").empty() && !yes(info, u"bRequestedBlockOnAsyncLoading"), "nothing is prepared any more");
            Expect(to.Get<std::u16string>(u"m_Chapter").empty() && !s.game_was_loaded, "the player is in the chapter");
            Expect(LoadChapter(machine, s, u"TOWN", error) && cleaned == 3, "once");

            // What can go wrong
            count(*game, u"TownTravel") = 0;
            s.load_package = [](const std::u16string&, const std::function<void(ScriptObject*)>&) {};
            put(engine, u"LoadedLevelsForPendingMapChange", nullptr), InsertInArray(ElementOf(machine, engine, u"LevelsToLoadForPendingMapChange"), list(engine, u"LevelsToLoadForPendingMapChange"), 0, 1);
            Expect(!LoadChapter(machine, s, u"Village", error) && error == u"LoadChapter/CommitMapChange failed (Village)" && cleaned == 4, "what was prepared is forgotten; one that does not come is not there");
        }

        // The player comes into the chapter, with the level that was there between the two
        void Arrives()
        {
            Person& p = town();
            EngineState& s = p.state;
            ScriptObject &info = *p.info, &between = make(u"Engine.Object"), &its_info = make(u"Engine.WorldInfo"), &its_graph = make(u"Engine.Sequence");
            ScriptObject &lasting = make(u"Engine.Object"), &lasting_info = make(u"Engine.WorldInfo"), &lasting_graph = make(u"Engine.Sequence"), &world_graph = *s.levels[0].graphs[0];
            const auto part = [&](const char16_t* cls, const char16_t* package, ScriptObject* level, ScriptObject& in_world) -> ScriptObject& {
                ScriptObject& one = make(cls);
                named(one, u"PackageName") = name(package), in(one, u"LoadedLevel") = level, put(in_world, u"StreamingLevels", &one);
                return one;
            };
            ScriptObject &entry = part(u"Engine.LevelStreamingKismet", u"Tunnel", nullptr, info), &chapter = part(u"Engine.LevelStreamingPersistent", u"Town", &lasting, info);
            part(u"Engine.LevelStreamingKismet", u"Street", nullptr, lasting_info);
            ScriptObject& named_there = part(u"Engine.LevelStreamingKismet", u"Tunnel", nullptr, lasting_info);
            s.levels.resize(3);
            s.levels[1].object = &lasting, s.levels[1].actors = { &lasting_info }, s.levels[1].graphs = { &lasting_graph };
            s.levels[2].object = &between, s.levels[2].actors = { &its_info }, s.levels[2].graphs = { &its_graph };
            const auto step = [&](const char16_t* cls, const char16_t* to, int32_t where) {
                ScriptObject& one = make(cls);
                const Members data = Inside(machine, one, u"m_Data");
                data.Get<std::u16string>(u"m_Chapter") = to, data.Get<int32_t>(u"m_EntryID") = where, put(its_graph, u"SequenceObjects", &one);
            };
            step(u"SHGame.SeqAct_ChapterTravel", u"Town", 7), step(u"SHGame.SeqAct_ChapterTravel", u"Village", 8), step(u"SHGame.SeqAct_Chapter", u"Town", 9);

            // Blows of weapons that are gone, and effects that nobody shows
            ScriptObject &blows = *(s.blows = &make(u"SHGame.MeleeAttackCache")), &held = make(u"SHGame.MeleeAttackCache_WpnRecord"), &pool = *(in(info, u"MyEmitterPool") = &make(u"SHGame.SHEmitterPool")), &effect = make(u"Engine.ParticleSystemComponent");
            in(held, u"m_WpnModel") = &effect, count(held, u"m_RefCount") = 1;
            for (ScriptObject* one : { static_cast<ScriptObject*>(nullptr), &held, &make(u"SHGame.MeleeAttackCache_WpnRecord") })
                put(blows, u"m_WpnRecords", one);
            for (ScriptObject* by : { &held, &make(u"SHGame.MeleeAttackCache_WpnRecord"), static_cast<ScriptObject*>(nullptr) })
            {
                ScriptObject& one = make(u"SHGame.MeleeAttackCache_AnmRecord");
                in(one, u"m_PawnMesh") = &effect, count(one, u"m_RefCount") = 1, in(one, u"m_WpnRecord") = by, put(blows, u"m_AnmRecords", &one);
            }
            in(effect, u"Template") = &make(u"Engine.ParticleSystem"), put(pool, u"PoolComponents", nullptr), put(pool, u"PoolComponents", &effect);

            const Members to = Inside(machine, *game, u"m_ChapterTransitionData");
            const auto comes = [&](const char16_t* where) {
                to.Get<std::u16string>(u"m_Chapter") = u"TOWN", to.Get<ScriptObject*>(u"m_EntryLevel") = &between, to.Get<std::u16string>(u"m_EntryPackage") = u"Tunnel";
                s.chapter.arrives = s.game_was_loaded = true, s.chapter_was_chosen = false, s.chapter.entry = 0;
                ArriveInChapter(machine, s, where);
            };
            comes(u"Village");
            Expect(s.game_was_loaded && !in(entry, u"LoadedLevel") && to.Get<ScriptObject*>(u"m_EntryLevel") == &between, "another chapter is not where they go");
            comes(u"Town");
            Expect(in(entry, u"LoadedLevel") == &between && yes(entry, u"bIsVisible") && yes(entry, u"bHasBeenAddedToWorld") && yes(entry, u"bShouldBeLoaded") && yes(entry, u"bShouldBeVisible"), "the level in between is a part of the world again");
            Expect(in(its_graph, u"ParentSequence") == &lasting_graph && nth(lasting_graph, u"SequenceObjects", 0) == &its_graph && nth(lasting_graph, u"NestedSequences", 0) == &its_graph, "and its steps belong to those of the level that names it");
            Expect(s.chapter.entry == 7 && s.chapter_was_chosen && !s.chapter.arrives && !s.game_was_loaded, "the step that leads here says where they come in");
            Expect(to.Get<std::u16string>(u"m_Chapter").empty() && !to.Get<ScriptObject*>(u"m_EntryLevel") && to.Get<std::u16string>(u"m_EntryPackage").empty(), "the way is over");
            Expect(list(blows, u"m_WpnRecords").count == 1 && nth(blows, u"m_WpnRecords", 0) == &held && list(blows, u"m_AnmRecords").count == 1, "what is known of old blows is forgotten");
            Expect(list(pool, u"PoolComponents").count == 1 && !in(effect, u"Template"), "and effects that rest show nothing");

            named(named_there, u"PackageName") = name(u"Bridge"), list(lasting_graph, u"SequenceObjects").count = list(lasting_graph, u"NestedSequences").count = 0;
            comes(u"Town");
            Expect(in(its_graph, u"ParentSequence") == &world_graph && nth(world_graph, u"NestedSequences", 0) == &its_graph && s.chapter.entry == 7, "or to the world's own");
            s.hidden_levels.push_back(s.levels.back()), s.levels.pop_back();
            comes(u"Town");
            Expect(!yes(entry, u"bIsVisible") && !yes(entry, u"bHasBeenAddedToWorld") && yes(entry, u"bShouldBeLoaded") && yes(entry, u"bShouldBeVisible"), "one that is hidden has yet to come");
            s.hidden_levels.pop_back();
            Expect(fails([&] { comes(u"Town"); }, "nobody knows"), "a level that nobody knows");
            in(chapter, u"LoadedLevel") = nullptr;
        }

        // Another world
        void Loads()
        {
            Person& p = town();
            EngineState& s = p.state;
            const Around_ around = surroundings(p);
            ScriptObject &engine = *s.engine, &waits = make(u"Engine.Actor"), &before = *p.info;
            SettingsFiles files;
            files.Make(SettingsFiles::FileFor(u"Game"), u"Engine.GameInfo").Add(u"DefaultGame", u"SHGame.SHGameInfo");
            for (const char16_t* cls : { u"SHGame.SHGameInfo", u"Engine.GameInfo", u"Engine.DefaultPhysicsVolume" })
                byte(*machine.DefaultObject(kind(cls)), u"Role") = 3;
            in(*machine.DefaultObject(kind(u"SHGame.SHGameInfo")), u"SHSpecialEffects") = &make(u"SHGame.SHSpecialEffectsManager");
            world.UseSettings(&files);
            for (int i = 0; i < 5; i++)
                put(engine, u"ObjectReferencers", &waits);
            more(*around.saves, u"RegistredEntries").Get<ScriptObject*>(u"Registrator") = &waits, s.saved.changes_map = true;
            std::u16string error;
            const auto load = [&](const char16_t* address) { return LoadMap(machine, s, ReadAddress(nullptr, address), error); };
            Expect(fails([&] { load(u"Town"); }, "reading"), "nobody reads maps");

            Person& q = town();
            EngineState& t = q.state;
            surroundings(q), t.engine = &engine, put(engine, u"GamePlayers", local);
            t.load_package = [&](const std::u16string& package, const std::function<void(ScriptObject*)>& then) { then(package == u"Town" ? world.Find(u"Town.TheWorld") : nullptr); };
            const auto load_ = [&](const char16_t* address) { return LoadMap(machine, t, ReadAddress(nullptr, address), error); };
            Expect(!load_(u"Nowhere?chapter=One") && error == u"Failed to load package 'Nowhere'" && t.levels.empty() && t.saved.next_map.empty() && !t.chapter.comes && !yes(engine, u"LoadMapInProgress"), "a map that is not there");
            Expect(!nth(engine, u"ObjectReferencers", 3) && nth(engine, u"ObjectReferencers", 4) == &waits, "the engine holds nothing of the one before");
            Expect(fails([&] { load_(u"Town?Mutator=Fog"); }, "rules"), "no rules are changed");
            newcomer = &make(u"SHGame.SHPlayerController"), error.clear();
            ScriptObject& its = *world.Find(u"Town.TheWorld.PersistentLevel.WorldInfo_0");
            in(its, u"Game") = nullptr, yes(its, u"bBegunPlay") = false;
            Expect(load_(u"Town?a=1") && error.empty() && t.levels.size() == 1 && t.levels[0].actors.at(0) == &its && in(its, u"Game") && &its != &before, "a new world");
            Expect(in(*local, u"Actor") == newcomer && yes(its, u"bBegunPlay") && yes(engine, u"bWorldWasLoadedThisTick") && !t.saved.changes_map, "with the player in it");
            const Members last = Inside(machine, engine, u"LastURL");
            Expect(last.Get<std::u16string>(u"Map") == u"Town" && last.Get<ScriptArray>(u"Op").count == 1 && *reinterpret_cast<const std::u16string*>(last.Get<ScriptArray>(u"Op").data) == u"a=1", "the engine knows where it is");
            in(*newcomer, u"Outer") = t.levels[0].object, t.levels[0].actors.push_back(newcomer);
            newcomer = t.pickups = nullptr, t.load_package = [&](const std::u16string&, const std::function<void(ScriptObject*)>& then) {
                in(its, u"Game") = nullptr, yes(its, u"bBegunPlay") = false; // as it is read
                then(world.Find(u"Town.TheWorld"));
            };
            Expect(load_(u"Town?chapter=Town") && t.chapter.comes && !in(*local, u"Actor"), "a map that is a chapter; somebody may not come in");
            world.UseSettings(nullptr);
        }

        void Run() { Tells(), Prepares(), Changes(), Arrives(), Loads(); }
    };
}

int main() { return RunTest<Maps>(); }
