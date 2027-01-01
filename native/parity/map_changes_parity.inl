// Part of ParityTest (script_test.cpp): from one map to the next, and from chapter to chapter. No map is read here, so that a level which the game has
// loaded already takes the place of the lasting one.

        void RunMapChanges(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            constexpr uint32_t kTell = 0x826D5648, kRenew = 0x82BF55A8, kPool = 0x82BA1280, kBlows = 0x82B0F318, kArrive = 0x82BFFCD0, kPrepare = 0x825C4F50, kCommit = 0x825C5258, kLoad = 0x82B64B48, kMap = 0x82B647A0;
            constexpr uint32_t kRead = 0x8275CF48, kUrlSize = 68, kArrives = 0x837ABD2C, kChosen = 0x837ABD30, kEntry = 0x837ABD38, kLoaded = 0x837ABDF8, kComes = 0x837AB7BC, kNext = 0x837CDDE4;
            constexpr const char* kTitles[] = { "a level's steps hear that it begins", "animations for a new map", "effects that rest forget", "blows of nobody", "a chapter is entered", "a map takes the lasting level's place",
                "a chapter takes the place of another", "a map that is not there", "a part of the world is wanted, perhaps once the next map is there" };
            enum Part { kTells, kAnimations, kResting, kForms, kEnters, kChanges, kChapter, kNoMap, kWanted };
            const auto small = [](uint32_t kind) { return kind < kEnters || kind >= kNoMap; };
            ScriptObject* const info = Native::Steps::WorldInfo(m_engine);
            ScriptObject* const engine = m_engine.engine;
            ScriptObject* const game = info ? Native::GameOf(m_machine, m_engine) : nullptr;
            if (!game || !engine)
                return;
            std::vector<ScriptObject*> graphs, parts;
            for (const Native::Level& level : m_levels)
                for (ScriptObject* const graph : level.graphs)
                    if (graph)
                        graphs.push_back(m_machine.Use(graph));
            const ScriptArray& all = Native::Field<ScriptArray>(m_machine, *info, u"StreamingLevels");
            for (int32_t i = 0; i < all.count; i++)
                if (ScriptObject* const part = m_machine.Use(reinterpret_cast<ScriptObject**>(all.data)[i]); part && Native::Field<ScriptObject*>(m_machine, *part, u"LoadedLevel"))
                    parts.push_back(part);
            const std::vector<Native::Level> hidden = HiddenLevels(*info);
            const Native::EngineState::SavedGames known = SavedGamesThere();
            const auto chapter_before = m_engine.chapter;
            const bool chosen_before = m_engine.chapter_was_chosen, loaded_before = m_engine.game_was_loaded;
            const std::tuple rest = std::make_tuple(m_engine.lines, m_engine.brief_lines, m_engine.current, m_engine.subsystems, m_engine.solid, m_engine.bodies, m_engine.solid_scene);
            for (uint32_t kind = 0; kind < std::size(kTitles); kind++)
            {
                const char* const title = kTitles[kind];
                uint32_t good = 0, bad = 0, left = 0;
                std::map<std::string, uint32_t> reasons;
                if ((kind == kTells && graphs.empty()) || (kind >= kEnters && kind != kNoMap && parts.empty()) || (kind == kAnimations && !m_engine.animations) || (kind == kForms && !m_engine.blows))
                    continue;
                ScriptObject* const pool = m_machine.Use(Native::Field<ScriptObject*>(m_machine, *info, u"MyEmitterPool"));
                if (kind == kResting && !pool)
                    continue;
                for (uint32_t round = g_from; round < g_from + m_rounds; round++)
                {
                    m_shown = bad >= 3 ? m_show : 0, g_running = title, g_arena = kArena;
                    m_random.seed(round);
                    m_engine.memories = Memories();
                    std::vector<Put> puts;
                    const auto put = [&](ScriptObject& o, const char16_t* name) -> std::byte* {
                        const ObjectVariable& v = Native::VariableOf(m_machine, *m_machine.Use(&o)->type, name);
                        puts.push_back({ &o, &v, std::make_unique<Block>(v) });
                        Native::CopyValue(v, puts.back().value->data, o.data + v.offset);
                        return puts.back().value->data;
                    };
                    const auto inside = [&](ScriptObject& o, const char16_t* name) { return Native::Members(m_machine, *Native::VariableOf(m_machine, *m_machine.Use(&o)->type, name).structure, put(o, name)); };

                    // Things of a level that goes and comes back within one frame: the original does not know yet that they were written, and leaves them as they
                    // were made. Natively it is known at once.
                    const size_t from = parts.empty() ? 0 : Pick(uint32_t(parts.size()));
                    ScriptObject* part = nullptr;
                    for (size_t i = 0; i < parts.size() && !part; i++)
                        if (ScriptObject* const one = parts[(from + i) % parts.size()]; (kind != kChanges && kind != kChapter) || !Native::HasThings(m_machine, m_engine, m_world.Names().Text(Native::Field<ScriptName>(m_machine, *one, u"PackageName"))))
                            part = one;
                    const ScriptName package = part ? Native::Field<ScriptName>(m_machine, *part, u"PackageName") : ScriptName{};
                    ScriptObject* const level = part ? m_machine.Use(Native::Field<ScriptObject*>(m_machine, *part, u"LoadedLevel")) : nullptr;
                    const std::u16string name = m_world.Names().Text(package);
                    std::u16string chapter = name;
                    const uint32_t flags = Pick(8);
                    ScriptObject* const graph = graphs.empty() ? nullptr : graphs[Pick(uint32_t(graphs.size()))];
                    m_engine.chapter.arrives = Pick(2) != 0, m_engine.chapter.entry = int32_t(Pick(5)), m_engine.chapter_was_chosen = Pick(2) != 0, m_engine.game_was_loaded = Pick(2) != 0;
                    const auto started = m_engine.chapter;
                    const bool started_chosen = m_engine.chapter_was_chosen, started_loaded = m_engine.game_was_loaded;

                    if (kind == kForms)
                        for (const char16_t* const list : { u"m_AnmRecords", u"m_WpnRecords" })
                        {
                            const ScriptArray& known = Native::Field<ScriptArray>(m_machine, *m_machine.Use(m_engine.blows), list);
                            for (int32_t i = 0; i < known.count; i++)
                                if (ScriptObject* const one = m_machine.Use(reinterpret_cast<ScriptObject**>(known.data)[i]); one && Pick(3) == 0)
                                {
                                    if (Pick(3))
                                        As<int32_t>(put(*one, u"m_RefCount")) = int32_t(Pick(2));
                                    else
                                        As<ScriptObject*>(put(*one, list[2] == u'A' ? u"m_PawnMesh" : +u"m_WpnModel")) = nullptr;
                                }
                        }
                    if (kind == kEnters || kind == kChapter)
                    {
                        const Native::Members next = inside(*game, u"m_ChapterTransitionData");
                        const bool in_between = Pick(3) != 0 && std::ranges::any_of(m_levels, [&](const Native::Level& l) { return l.object == level; });
                        if (kind == kEnters)
                            chapter = std::array{ u"BUS_Main", u"MON_Main", u"SHMenu", u"00_PE_Town" }[Pick(4)];
                        next.Get<std::u16string>(u"m_Chapter") = Pick(5) ? chapter : u"XYZ", next.Get<int32_t>(u"m_EntryID") = int32_t(Pick(6)), next.Get<bool>(u"m_Teleport") = Pick(2) != 0;
                        if (kind == kEnters && in_between)
                            next.Get<ScriptObject*>(u"m_EntryLevel") = level, next.Get<std::u16string>(u"m_EntryPackage") = name;
                    }
                    if (kind == kChanges)
                    {
                        Native::Members next(m_machine, *engine->type, engine->data);
                        ScriptArray &names = As<ScriptArray>(put(*engine, u"LevelsToLoadForPendingMapChange")), &there = As<ScriptArray>(put(*engine, u"LoadedLevelsForPendingMapChange"));
                        const bool none = Pick(8) == 0, waits = Pick(8) == 0;
                        Native::ResizeArray(next.ElementOf(u"LevelsToLoadForPendingMapChange"), names, none ? 0 : 1), Native::ResizeArray(next.ElementOf(u"LoadedLevelsForPendingMapChange"), there, waits ? 0 : 1);
                        if (!none)
                            *reinterpret_cast<ScriptName*>(names.data) = package;
                        if (!waits)
                            *reinterpret_cast<ScriptObject**>(there.data) = level;
                        if (Pick(2))
                        {
                            const ObjectVariable& element = next.ElementOf(u"PendingLevelStreamingStatusUpdates");
                            ScriptArray& changes = As<ScriptArray>(put(*engine, u"PendingLevelStreamingStatusUpdates"));
                            Native::ResizeArray(element, changes, 1 + int32_t(Pick(3)));
                            for (int32_t i = 0; i < changes.count; i++)
                            {
                                const Native::Members change(m_machine, *element.structure, changes.data + size_t(i) * element.element_size);
                                change.Get<ScriptName>(u"PackageName") = Native::Field<ScriptName>(m_machine, *parts[Pick(uint32_t(parts.size()))], u"PackageName");
                                change.Get<bool>(u"bShouldBeLoaded") = true, change.Get<bool>(u"bShouldBeVisible") = Pick(2) != 0;
                            }
                        }
                    }
                    if (kind == kChapter)
                    {
                        if (Pick(3) == 0) // others were about to come
                        {
                            Native::Members next(m_machine, *engine->type, engine->data);
                            ScriptArray& names = As<ScriptArray>(put(*engine, u"LevelsToLoadForPendingMapChange"));
                            Native::ResizeArray(next.ElementOf(u"LevelsToLoadForPendingMapChange"), names, 1), *reinterpret_cast<ScriptName*>(names.data) = package;
                        }
                        As<bool>(put(*engine, u"bAsyncChapterLoads")) = Pick(2) != 0;
                    }
                    const std::u16string text = std::array{ u"SHSuper?chapter=BUS_Main", u"SHMenu", u"SHEntry", u"XYZ?chapter=" }[Pick(4)];
                    const Native::MapAddress address = Native::ReadAddress(nullptr, text);
                    ScriptObject* const player = m_machine.Use(Native::Field<ScriptObject*>(m_machine, *info, u"ControllerList"));
                    if (kind == kWanted)
                        As<bool>(put(*engine, u"bShouldCommitPendingMapChange")) = Pick(3) != 0;
                    if (kind == kNoMap && Pick(2))
                        inside(*engine, u"LastURL").Get<std::u16string>(u"Map") = u"SHMenu";

                    std::vector<ScriptObject*> played; // what the mixer plays at this moment
                    const uint32_t client = Read32(Read32(kEngine) + 1116), device = client ? Read32(client + 220) : 0;
                    for (uint32_t i = 0; device && i < Read32(device + 108); i++)
                        if (const uint32_t wave = Read32(Read32(Read32(device + 104) + 4 * i) + 8))
                            if (ScriptObject* const sound = Read32(wave + 8) ? ObjectFrom(wave + 8) : nullptr)
                                played.push_back(sound);

                    std::vector<std::u16string> asked;
                    g_packages_asked.clear();
                    std::u16string error, their_error;
                    uint32_t done = 1, their_done = 1;
                    LoadingFilms own;
                    own.knows_all = Pick(2) != 0;
                    g_films = own, g_no_films = true;
                    m_engine.loading_films.show = [&own](const std::u16string& film) { return own.Show(film); };
                    m_engine.has_package = [](const std::u16string&) { return false; };
                    m_engine.load_package = [&](const std::u16string& wanted, const std::function<void(ScriptObject*)>& then) {
                        asked.push_back(wanted);
                        then(kind == kNoMap || wanted == u"XYZ" ? nullptr : m_world.Find(wanted + u".TheWorld"));
                    };
                    const auto native = [&] {
                        m_engine.hidden_levels = hidden, m_engine.level_requests = int32_t(Read32(Read32(kWorld) + 412)), m_engine.loads = [] { return false; }, m_engine.saved = known, m_engine.clock = [] { return 0.0; };
                        m_engine.saved.silence = [&](bool interface_too) { // 8250AD70: the mixer stops what it plays
                            for (ScriptObject* const sound : played)
                                if (Native::Field<ScriptArray>(m_machine, *sound, u"WaveInstances").count > 0 && (interface_too || !Native::Field<bool>(m_machine, *sound, u"bIsUISound"))) // what had ended before gave its place in the mixer back
                                    Native::HaltSound(m_machine, m_engine, *sound);
                        };
                        m_engine.map_contents = MapContentsFrom(Native::Field<ScriptObject*>(m_machine, *game, u"MapWorker"));
                        m_engine.address = GuestAddress(Read32(kWorld) + 220);
                        PutNatively(puts);
                        switch (kind)
                        {
                        case kTells: Native::TellGraph(m_machine, m_engine, *graph, { (flags & 1) != 0, (flags & 2) != 0, (flags & 4) != 0 }); break;
                        case kAnimations: Native::RenewAnimations(m_machine, m_engine); break;
                        case kResting: Native::EmptyEffectPool(m_machine, m_engine, *pool); break;
                        case kForms: Native::ForgetOldBlows(m_machine, *m_engine.blows); break;
                        case kEnters: Native::ArriveInChapter(m_machine, m_engine, chapter); break;
                        case kChanges: done = Native::CommitMapChange(m_machine, m_engine); break;
                        case kChapter: done = Native::LoadChapter(m_machine, m_engine, chapter, error); break;
                        case kNoMap: done = Native::LoadMap(m_machine, m_engine, address, error); break;
                        case kWanted: m_machine.Tell(*player, u"ClientUpdateLevelStreamingStatus", package, (flags & 1) != 0, (flags & 2) != 0, (flags & 4) != 0); break;
                        }
                        m_machine.ClearWarnings();
                        // The programs here know every class. In the memory file only what was loaded then is there.
                        if (ScriptObject*& person = Native::Field<ScriptObject*>(m_machine, *game, u"DefaultPawnClass"); person && !m_to_guest.contains(person))
                            person = nullptr;
                    };
                    const auto original = [&]() -> uint32_t {
                        PutInOriginal(puts);
                        const auto letters = [&](const std::u16string& s) {
                            const uint32_t at = Allocate(uint32_t(2 * s.size()) + 2), whole = Allocate(12);
                            for (uint32_t k = 0; k < s.size(); k++)
                                GuestMemory::Write16(at + 2 * k, uint16_t(s[k]));
                            Write32(whole, at), Write32(whole + 4, uint32_t(s.size()) + 1), Write32(whole + 8, uint32_t(s.size()) + 1);
                            return whole;
                        };
                        const auto call = [&](uint32_t function, uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
                            PPCContext& ctx = NewContext();
                            ctx.r3.u64 = a, ctx.r4.u64 = b, ctx.r5.u64 = c, ctx.r6.u64 = d;
                            const uint32_t code = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), function));
                            their_done = ctx.r3.u32;
                            return code;
                        };
                        Write32(kArrives, started.arrives), Write32(kEntry, uint32_t(started.entry)), Write32(kChosen, started_chosen), Write32(kLoaded, started_loaded);
                        FilesForOriginal(), g_ticks = 0;
                        g_only_ends = true;
                        g_package_comes = [&](const std::u16string& wanted) { ScriptObject* const there = m_world.Find(wanted + u".TheWorld"); return there ? Read32(m_to_guest.at(there) + 40) : 0; };
                        const struct Ended { ~Ended() { g_only_ends = false, g_package_comes = nullptr, g_ticks.reset(); } } ended;
                        const uint32_t complaint = Allocate(12), whole = m_to_guest.at(engine);
                        uint32_t code = 0;
                        switch (kind)
                        {
                        case kTells: code = call(kTell, m_to_guest.at(graph), flags & 1, flags >> 1 & 1, flags >> 2 & 1); break;
                        case kAnimations: code = call(kRenew, m_to_guest.at(m_engine.animations), 0, 0, 0); break;
                        case kResting: code = call(kPool, m_to_guest.at(pool), 0, 0, 0); break;
                        case kForms: code = call(kBlows, m_to_guest.at(m_engine.blows), 0, 0, 0); break;
                        case kEnters: code = call(kArrive, letters(chapter), 0, 0, 0); break;
                        case kChanges: code = call(kCommit, whole, 0, 0, 0); break;
                        case kChapter: code = call(kLoad, whole, letters(chapter), complaint, 0); break;
                        case kWanted: // 82541790
                        {
                            PPCContext& ctx = NewContext();
                            const uint32_t part_at = m_to_guest.at(part);
                            ctx.r3.u64 = m_to_guest.at(player), ctx.r4.u64 = uint64_t(Read32(part_at + 60)) << 32 | Read32(part_at + 64);
                            ctx.r5.u64 = flags & 1, ctx.r6.u64 = flags >> 1 & 1, ctx.r7.u64 = flags >> 2 & 1;
                            code = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), 0x82541790));
                            break;
                        }
                        case kNoMap:
                            const uint32_t url = Allocate(kUrlSize);
                            code = call(kRead, url, 0, Read32(letters(text)), 0);
                            code = code ? code : call(kMap, whole, url, 0, complaint);
                            break;
                        }
                        if (size_t told = 0; !code)
                            code = TellOfFiles(told);
                        // The original keeps the sets in the order of the numbers of their names, which say nothing
                        if (const uint32_t cache = m_engine.animations ? m_to_guest.at(m_engine.animations) : 0; cache && (kind == kAnimations || kind == kNoMap))
                        {
                            const ScriptArray& sets = Native::Field<ScriptArray>(m_machine, *m_engine.animations, u"m_AnimSetRecords");
                            const uint32_t first = Read32(cache + 76), count = Read32(cache + 80);
                            for (uint32_t i = 0; i < count && i < uint32_t(sets.count); i++)
                                for (uint32_t k = i; k < count; k++)
                                    if (NameFrom(first + 24 * k) == Native::InList(m_machine, *m_engine.animations, u"m_AnimSetRecords", sets, int32_t(i)).Get<ScriptName>(u"m_Name"))
                                        for (uint32_t at = 0; at < 24; at += 4)
                                        {
                                            const uint32_t one = Read32(first + 24 * i + at);
                                            Write32(first + 24 * i + at, Read32(first + 24 * k + at)), Write32(first + 24 * k + at, one);
                                        }
                        }
                        their_done = kind < kChanges || kind == kWanted ? 1 : their_done, their_error = GuestText(complaint), g_warnings = 0;
                        return code;
                    };
                    std::string why;
                    const int outcome = Both(title, "round " + std::to_string(round) + ", " + Plain(kind == kNoMap ? text : name), kind == kTells ? *graph : *info, round, why, native, original, [&](const Check&, const Differ& differ) {
                        const auto same = [&](const std::string& of, uint32_t theirs, uint32_t ours) {
                            if (theirs != ours)
                                differ(of, std::to_string(theirs), std::to_string(ours));
                        };
                        same("whether it worked", their_done, done), same("the next one is entered", Read32(kArrives), m_engine.chapter.arrives), same("where", Read32(kEntry), uint32_t(m_engine.chapter.entry));
                        same("chosen", Read32(kChosen), m_engine.chapter_was_chosen), same("from a saved game", Read32(kLoaded), m_engine.game_was_loaded);
                        if (their_error != error)
                            differ("what went wrong", Plain(their_error), Plain(error));
                        if (kind != kNoMap && asked != g_packages_asked)
                            differ("the packages that are to come", g_packages_asked.empty() ? "" : Plain(g_packages_asked[0]), asked.empty() ? "" : Plain(asked[0]));
                        if (kind == kNoMap)
                            same("a chapter comes", Read32(kComes), m_engine.chapter.comes), same("the next map", Read32(kNext + 4), uint32_t(m_engine.saved.next_map.size()));
                        if (small(kind))
                            return;
                        const uint32_t world = Read32(kWorld);
                        const std::vector<Native::Level> theirs = LevelsFrom();
                        const auto same_levels = [&](const char* of, const std::vector<Native::Level>& a, const std::vector<Native::Level>& b) {
                            same(of, uint32_t(a.size()), uint32_t(b.size()));
                            for (const Native::Level& one : a)
                                if (const auto it = std::ranges::find_if(b, [&](const Native::Level& l) { return l.object == one.object; }); it == b.end())
                                    differ(std::string(of) + ", " + Plain(one.object->path), "there", "not there");
                                else
                                    same(std::string(of) + ", " + Plain(one.object->path) + ": actors", one.actors == it->actors, true), same("those with a turn", one.with_tick == it->with_tick, true);
                        };
                        std::vector<Native::Level> hidden_here = m_engine.hidden_levels; // without those that no part of the world has any more: they go when nobody needs them
                        const ScriptArray& present = Native::Field<ScriptArray>(m_machine, *info, u"StreamingLevels");
                        std::erase_if(hidden_here, [&](const Native::Level& l) {
                            for (int32_t i = 0; i < present.count; i++)
                                if (ScriptObject* const part = m_machine.Use(Native::Steps::At(present, i)); part && Native::Field<ScriptObject*>(m_machine, *part, u"LoadedLevel") == l.object)
                                    return false;
                            return true;
                        });
                        same_levels("levels", theirs, m_engine.levels), same_levels("hidden levels", HiddenLevels(*info), hidden_here);
                        same("requests", Read32(world + 412), uint32_t(m_engine.level_requests)), same("areas that wait", Read32(world + 668), uint32_t(m_engine.areas_wait));
                    });
                    g_no_films = false, m_engine.loading_films = {}, m_engine.has_package = nullptr, m_engine.load_package = nullptr;
                    m_engine.chapter = chapter_before, m_engine.chapter_was_chosen = chosen_before, m_engine.game_was_loaded = loaded_before, m_engine.areas_wait = 0;
                    m_engine.hidden_levels.clear(), m_engine.arriving = {}, m_engine.levels_to_show.clear(), m_engine.levels_to_unload.clear(), m_engine.loads = {}, m_engine.clock = {}, m_engine.saved = {}, m_engine.map_contents = {};
                    m_engine.levels = m_levels, m_engine.scene = Read32(Read32(kWorld) + 64), m_engine.world = ObjectFrom(kWorld), m_engine.address = {};
                    std::tie(m_engine.lines, m_engine.brief_lines, m_engine.current, m_engine.subsystems, m_engine.solid, m_engine.bodies, m_engine.solid_scene) = rest;
                    good += outcome == 1, bad += outcome == 0, left += outcome < 0;
                    if (outcome < 0)
                        reasons[why]++;
                }
                Report(title, good, bad, left, reasons, functions, compared, untested, wrong, runs, abandoned, missing);
            }
        }
