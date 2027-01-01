// Part of ParityTest (script_test.cpp): the engine's own turn in a frame. The world's turn, the interface's films and drawing are compared elsewhere; here it
// is only noted when they come. No map is read.

        void RunEngineTurn(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            constexpr uint32_t kTurn = 0x82B64680, kTravel = 0x82B649F8, kAnimations = 0x82BF5780, kLoaded = 0x82BF67A0, kDetail = 0x82698288, kBrowse = 0x825C1E40, kWatch = 0x82B635B8, kRead = 0x8275CF48, kUrlSize = 68;
            constexpr uint32_t kReadyIn = 0x837CFC34, kHidden = 0x837CFC30, kLooksIn = 0x837CFC38, kEnough = 0x837CFC2C, kLastLevel = 0x837AAE54, kComes = 0x837AB7BC, kSaved = 0x837ABD34, kChosen = 0x837ABD30, kSince = 0x837ABD40;
            constexpr uint32_t kSaves = 0x837AB04C, kSaveShows = 0x837AB7CC, kLater = 0x837AB7C0, kLaterHow = 0x83790140, kWork = 0x837A9654, kWorkOfOther = 0x837A9664, kSounds = 0x829F8E20, kFilms = 0x8298BC48, kPictures = 0x82A05D30, kEnds = 0x8379878C;
            constexpr const char* kTitles[] = { "another map is asked for", "the player's animations are loaded one after the other", "less is shown when it takes long", "the engine goes to a map", "the game can begin", "a whole turn of the engine" };
            enum Part { kAsks, kSets, kShows, kGoes, kReady, kWhole };
            ScriptObject* const info = Native::Steps::WorldInfo(m_engine);
            ScriptObject* const engine = m_engine.engine;
            ScriptObject* const game = info ? Native::GameOf(m_machine, m_engine) : nullptr;
            if (!game || !engine)
                return;
            const uint32_t whole = m_to_guest.at(engine), client = Read32(whole + 1116), services = Read32(whole + 1436);
            const std::vector<Native::Level> hidden = HiddenLevels(*info);
            const auto chapter_before = m_engine.chapter;
            const bool chosen_before = m_engine.chapter_was_chosen;
            const std::tuple rest = std::make_tuple(m_engine.lines, m_engine.brief_lines, m_engine.current, m_engine.subsystems, m_engine.solid, m_engine.bodies, m_engine.solid_scene, m_engine.game_was_loaded, m_engine.map_contents);
            static std::vector<std::string> theirs;
            PPCFunc* const usual_pictures = PPC_LOOKUP_FUNC(GuestMemory::Base(), kPictures);
            const uint32_t services_turn = services ? Read32(Read32(services) + 284) : 0;
            PPCFunc* const usual_sounds = PPC_LOOKUP_FUNC(GuestMemory::Base(), kSounds);
            PPCFunc* const usual_films = PPC_LOOKUP_FUNC(GuestMemory::Base(), kFilms);
            PPCFunc* const usual_services = services_turn ? PPC_LOOKUP_FUNC(GuestMemory::Base(), services_turn) : nullptr;
            const auto parts = [&] {
                std::vector<ScriptObject*> all;
                const ScriptArray& list = Native::Field<ScriptArray>(m_machine, *info, u"StreamingLevels");
                for (int32_t i = 0; i < list.count; i++)
                    if (ScriptObject* const one = m_machine.Use(Native::Steps::At(list, i)))
                        all.push_back(one);
                return all;
            }();
            for (uint32_t kind = 0; kind < std::size(kTitles); kind++)
            {
                const char* const title = kTitles[kind];
                uint32_t good = 0, bad = 0, left = 0;
                std::map<std::string, uint32_t> reasons;
                if (kind == kSets && !m_engine.animations)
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
                    const float seconds = std::array{ 1.0f / 60, 1.0f / 30, 0.05f, 0.4f, 1.0f, 3.0f }[Pick(6)];
                    const Native::Travel how = std::array{ Native::Travel::Absolute, Native::Travel::Partial, Native::Travel::Relative }[Pick(3)];
                    std::u16string text = std::array{ u"XYZ?chapter=a", u"XYZ", u"?chapter=b", u"XYZ?restart", u"XYZ?failed", u"XYZ?closed", u"XYZ#door", u"XYZ?listen" }[Pick(8)];
                    ScriptObject* const saves = Native::SaveManager(m_machine, m_engine);
                    const auto last = [&](bool with_more) { // where the engine is: nowhere, so that nothing is read when it goes back there
                        const Native::Members address = inside(*engine, u"LastURL");
                        address.Get<std::u16string>(u"Map") = u"XYZ";
                        ScriptArray& options = address.Get<ScriptArray>(u"Op");
                        const std::vector<std::u16string> more = with_more ? std::vector<std::u16string>{ u"a=1", u"Listen", u"causeevent=start", u"listen=2" } : std::vector<std::u16string>{ u"a=1" };
                        const size_t from = with_more ? Pick(4) : 0;
                        Native::ResizeArray(address.ElementOf(u"Op"), options, int32_t(more.size() - from));
                        for (size_t i = from; i < more.size(); i++)
                            reinterpret_cast<std::u16string*>(options.data)[i - from] = more[i];
                    };
                    const auto wait = [&](bool saving) {
                        if (saves)
                            As<bool>(put(*saves, u"SaveInProgress")) = saving;
                    };

                    m_engine.turn = {};
                    auto& turn = m_engine.turn;
                    turn.least_rate = std::bit_cast<float>(Read32(client + 64));
                    const uint32_t work = Pick(4) * 700000, other = Pick(4) * 700000;
                    m_engine.map_contents = MapContentsFrom(Native::Field<ScriptObject*>(m_machine, *game, u"MapWorker"));
                    m_engine.chapter = chapter_before, m_engine.chapter_was_chosen = Pick(4) == 0;
                    m_engine.chapter.is_saved = Pick(2) != 0, m_engine.chapter.since = 100.0, m_engine.chapter.comes = Pick(3) == 0;
                    const double now = std::array{ 101.0, 150.0, 154.0, 170.0 }[Pick(4)];
                    turn.ready_in = Pick(3) ? 0.0f : std::array{ 0.01f, 0.5f, 5.0f }[Pick(3)], turn.stays_hidden = std::array{ 0.0f, 0.2f, 0.5f }[Pick(3)], turn.looks_in = std::array{ 0.0f, 0.01f, 0.5f }[Pick(3)];
                    turn.loaded_is_enough = Pick(2) != 0, turn.last_level = std::array{ 0, 3, 3, 5, 6 }[Pick(5)], turn.saves_on_their_way = Pick(3) == 0, turn.save_shows = std::array{ 0.0f, 0.02f, 1.0f }[Pick(3)];
                    if (kind == kAsks)
                        last(true), wait(Pick(2) != 0);
                    if (kind == kSets || (kind == kWhole && m_engine.animations && Pick(2)))
                    {
                        ScriptObject& cache = *m_engine.animations;
                        As<float>(put(cache, u"m_Time2Cleanup")) = std::array{ 0.0f, 0.01f, 0.5f }[Pick(3)], As<bool>(put(cache, u"m_Loading")) = Pick(5) == 0, As<bool>(put(cache, u"m_Dirty")) = Pick(5) != 0;
                        for (const char16_t* const name : { u"m_ItemRecords", u"m_AnimSetRecords" })
                        {
                            const ObjectVariable& v = Native::VariableOf(m_machine, *cache.type, name);
                            const ScriptArray& all = As<ScriptArray>(put(cache, name));
                            for (int32_t i = 0; i < all.count; i++)
                            {
                                const Native::Members one(m_machine, *v.element->structure, all.data + size_t(i) * v.element->element_size);
                                one.Get<int32_t>(u"m_RefCount") = int32_t(Pick(3));
                                if (name[2] == u'A')
                                    one.Get<uint8_t>(u"m_Priority") = uint8_t(Pick(2)), one.Get<bool>(u"m_NotFound") = Pick(5) == 0, one.Get<ScriptObject*>(u"m_AnimSet") = Pick(2) ? nullptr : one.Get<ScriptObject*>(u"m_AnimSet");
                            }
                        }
                    }
                    if (kind == kGoes)
                        last(Pick(2) != 0);
                    if (kind == kReady || kind == kWhole)
                    {
                        As<bool>(put(*game, u"bGameIsReadyToGo")) = Pick(3) == 0;
                        if (saves)
                            As<bool>(put(*saves, u"LoadInProgress")) = Pick(3) == 0;
                        for (ScriptObject* const part : parts)
                            if (Pick(12) == 0)
                            {
                                if (Pick(2))
                                    As<ScriptName>(put(*part, u"PackageName")) = {};
                                else
                                    As<ScriptObject*>(put(*part, u"LoadedLevel")) = nullptr;
                            }
                    }
                    if (kind == kWhole)
                    {
                        if (ScriptObject* const says = m_engine.presence)
                            As<float>(put(*says, u"m_ActivityTime")) = std::array{ 0.0f, 0.01f, 100.0f }[Pick(3)], As<bool>(put(*says, u"m_InCombat")) = Pick(2) != 0, As<int32_t>(put(*says, u"m_LocationVal")) = int32_t(Pick(4)), As<int32_t>(put(*says, u"m_ActivityVal")) = std::array{ 1, 4, 11 }[Pick(3)];
                        last(Pick(2) != 0), wait(Pick(4) == 0);
                        As<bool>(put(*engine, u"PostponedClientTravel")) = Pick(6) == 0, turn.travels_later = { text, uint8_t(how) };
                        As<uint8_t>(put(*engine, u"TransitionType")) = std::array<uint8_t, 6>{ 0, 1, 4, 4, 2, 3 }[Pick(6)];
                        As<bool>(put(*engine, u"bWorldWasLoadedThisTick")) = Pick(4) == 0;
                        if (Pick(5) == 0)
                            As<std::u16string>(put(*engine, u"TravelURL")) = text, As<uint8_t>(put(*engine, u"TravelType")) = uint8_t(how);
                        if (Pick(4) == 0)
                            As<std::u16string>(put(*info, u"NextURL")) = text, As<uint8_t>(put(*info, u"NextTravelType")) = uint8_t(how), As<float>(put(*info, u"NextSwitchCountdown")) = std::array{ 0.0f, 0.03f, 9.0f }[Pick(3)];
                        if (Pick(3) == 0)
                            As<ScriptObject*>(put(*info, u"Pauser")) = Pick(2) ? Native::Field<ScriptObject*>(m_machine, *Native::FirstPlayer(m_machine, m_engine), u"PlayerReplicationInfo") : nullptr;
                        As<bool>(put(*info, u"bRequestedBlockOnAsyncLoading")) = Pick(4) == 0;
                        As<float>(put(*info, u"TimeDilation")) = std::array{ 1.0f, 0.5f, 2.0f }[Pick(3)];
                        if (Pick(5) == 0)
                        {
                            const Native::Members next = inside(*engine, u"PendingChapter");
                            next.Get<bool>(u"bIsDirty") = true, next.Get<bool>(u"bShowLoadingScreen") = Pick(2) != 0, next.Get<std::u16string>(u"ChapterName") = u"XYZ";
                        }
                    }
                    const auto started = std::make_tuple(turn, m_engine.chapter, m_engine.chapter_was_chosen);

                    std::vector<std::string> ours;
                    std::vector<std::u16string> asked;
                    std::vector<uint32_t> notices_here, notices_there;
                    g_packages_asked.clear(), theirs.clear();
                    std::u16string error, their_error;
                    uint32_t done = 1, their_done = 1;
                    ScriptObject* comes = nullptr; // the package that the animations are in
                    LoadingFilms own;
                    own.knows_all = Pick(2) != 0;
                    g_films = own, g_no_films = true;
                    std::function<void(ScriptObject*)> then;
                    m_engine.loading_films.show = [&own](const std::u16string& film) { return own.Show(film); };
                    m_engine.loading_films.break_off = [&] { ours.push_back("ends the film"); };
                    m_engine.has_package = [](const std::u16string&) { return false; };
                    m_engine.load_package = [&](const std::u16string& wanted, const std::function<void(ScriptObject*)>& is_there) {
                        asked.push_back(wanted);
                        if (kind == kSets)
                            then = is_there;
                        else if (!wanted.ends_with(u"_SF"))
                            is_there(nullptr);
                    };
                    turn.keys = [&](float s) { ours.push_back(std::format("keys {:a}", double(s))); };
                    turn.world = [&](float s) { ours.push_back(std::format("world {:a}", double(s))); };
                    turn.still = [&] { ours.push_back("still"); };
                    turn.films = [&](float s) { ours.push_back(std::format("films {:a}", double(s))); };
                    turn.draw = [&] { ours.push_back("draws"); };
                    turn.work = [&] { return float(double(std::max(work, other)) * std::bit_cast<double>(uint64_t(Read32(0x83798748)) << 32 | Read32(0x8379874C))); };
                    turn.window_is_open = [&] { return true; };
                    if (services)
                        turn.services = [&](float s, bool after) { ours.push_back(std::format("services {:a} {}", double(s), after ? 2 : 1)); };
                    const auto native = [&] {
                        m_engine.hidden_levels = hidden, m_engine.level_requests = int32_t(Read32(Read32(kWorld) + 412)), m_engine.loads = [] { return false; }, m_engine.clock = [] { return 0.0; };
                        m_engine.load_now = [&](float s) {
                            if (std::isfinite(s)) // not to wait for all, which is another function
                                ours.push_back(std::format("loads {:a}", double(s)));
                        };
                        m_engine.sounds_now = [&](bool on) { ours.push_back(on ? "sounds of the world" : "sounds"); };
                        m_engine.show_notices = [&](ScriptObject&, float) { notices_here.push_back(0); };
                        m_engine.chapter.clock = [&] { return now; };
                        m_engine.address = GuestAddress(Read32(kWorld) + 220);
                        m_machine.Register(u"OurEngine.OurPostProcessManager.Tick", [&](Native::NativeCall&) { ours.push_back("pictures"); }); // screen_pictures_parity.inl
                        PutNatively(puts);
                        switch (kind)
                        {
                        case kAsks: Native::TravelTo(m_machine, m_engine, text, how); break;
                        case kSets:
                            Native::TickAnimations(m_machine, m_engine, seconds);
                            if (then)
                                comes = m_world.Find(asked.back()), then(comes);
                            break;
                        case kShows: Native::SetDetail(m_machine, m_engine, seconds); break;
                        case kGoes: done = Native::GoTo(m_machine, m_engine, Native::ReadAddress(nullptr, text), error); break;
                        case kReady: Native::WatchForReadiness(m_machine, m_engine, seconds); break;
                        case kWhole: Native::TickEngine(m_machine, m_engine, seconds); break;
                        }
                        m_machine.ClearWarnings();
                    };
                    const auto original = [&]() -> uint32_t {
                        PutInOriginal(puts);
                        const auto letters = [&](const std::u16string& s) {
                            const uint32_t at = Allocate(uint32_t(2 * s.size()) + 2);
                            for (uint32_t k = 0; k < s.size(); k++)
                                GuestMemory::Write16(at + 2 * k, uint16_t(s[k]));
                            return at;
                        };
                        const auto call = [&](uint32_t function, uint32_t a, uint32_t b, uint32_t c, float d) {
                            PPCContext& ctx = NewContext();
                            ctx.r3.u64 = a, ctx.r4.u64 = b, ctx.r5.u64 = c, ctx.f1.f64 = double(d);
                            const uint32_t code = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), function));
                            their_done = ctx.r3.u32;
                            return code;
                        };
                        const auto& [t, c, chosen] = started;
                        const auto real = [](uint32_t at, float value) { Write32(at, std::bit_cast<uint32_t>(value)); };
                        const uint64_t since = std::bit_cast<uint64_t>(c.since);
                        real(kReadyIn, t.ready_in), real(kHidden, t.stays_hidden), real(kLooksIn, t.looks_in), Write32(kEnough, t.loaded_is_enough), Write32(kLastLevel, uint32_t(t.last_level)), Write32(kComes, c.comes);
                        Write32(kSaved, c.is_saved), Write32(kChosen, chosen), Write32(kSince, uint32_t(since >> 32)), Write32(kSince + 4, uint32_t(since));
                        Write32(kSaves, uint32_t(t.saves_on_their_way)), real(kSaveShows, t.save_shows), Write32(kLater, letters(t.travels_later.first)), Write32(kLaterHow, t.travels_later.second);
                        Write32(kWork, work), Write32(kWorkOfOther, other), Write32(kEnds, 0);
                        FilesForOriginal(), g_ticks = uint64_t(now / 2e-8);
                        g_only_ends = true, g_finer_pictures = false, g_turn = &theirs, g_notices = &notices_there;
                        const auto table = [](uint32_t at) -> PPCFunc*& { return PPC_LOOKUP_FUNC(GuestMemory::Base(), at); };
                        table(kSounds) = [](PPCContext& ctx, uint8_t*) { theirs.push_back(ctx.r4.u32 & 0xFF ? "sounds of the world" : "sounds"); };
                        table(kFilms) = [](PPCContext&, uint8_t*) {};
                        table(kPictures) = [](PPCContext& ctx, uint8_t*) { // reads its number
                            const uint32_t frame = ctx.r4.u32, code = Read32(frame + 24), number = Allocate(4);
                            Write32(frame + 24, code + 1), ctx.r3.u64 = Read32(frame + 20), ctx.r5.u64 = number;
                            PPCFunc* const reads = PPC_LOOKUP_FUNC(GuestMemory::Base(), Read32(0x83776A38 + 4 * GuestMemory::Base()[code]));
                            reads(ctx, GuestMemory::Base());
                            Write32(frame + 24, Read32(frame + 24) + 1), theirs.push_back("pictures");
                        };
                        if (services_turn)
                            table(services_turn) = [](PPCContext& ctx, uint8_t*) { theirs.push_back(std::format("services {:a} {}", ctx.f1.f64, ctx.r5.u32)); };
                        g_package_comes = [&](const std::u16string&) { return 0u; };
                        if (kind == kSets || kind == kWhole)
                            g_package_comes = nullptr;
                        const auto end = [&] {
                            g_only_ends = false, g_turn = nullptr, g_notices = nullptr, g_package_comes = nullptr, g_ticks.reset();
                            table(kSounds) = usual_sounds, table(kFilms) = usual_films, table(kPictures) = usual_pictures;
                            if (services_turn)
                                table(services_turn) = usual_services;
                        };
                        const struct Ended { const decltype(end)& at_end; ~Ended() { at_end(); } } ended{ end };
                        const uint32_t complaint = Allocate(12);
                        uint32_t code = 0;
                        switch (kind)
                        {
                        case kAsks: code = call(kTravel, whole, letters(text), uint32_t(how), 0); break;
                        case kSets:
                            code = call(kAnimations, m_to_guest.at(m_engine.animations), 0, 0, seconds);
                            if (!code && !g_packages_asked.empty())
                                code = call(kLoaded, comes ? m_to_guest.at(comes) : 0, 0, 0, 0);
                            break;
                        case kShows: code = call(kDetail, Read32(whole + 1132), 0, 0, seconds); break;
                        case kGoes:
                        {
                            const uint32_t url = Allocate(kUrlSize);
                            code = call(kRead, url, 0, letters(text), 0);
                            code = code ? code : call(kBrowse, whole, url, complaint, 0);
                            break;
                        }
                        case kReady: code = call(kWatch, whole, 0, 0, seconds); break;
                        case kWhole: code = call(kTurn, whole, 0, 0, seconds); break;
                        }
                        if (size_t told = 0; !code)
                            code = TellOfFiles(told);
                        // The original keeps the sets in the order of the numbers of their names, which say nothing (map_changes_parity.inl)
                        if (const uint32_t cache = m_engine.animations && kind >= kGoes ? m_to_guest.at(m_engine.animations) : 0)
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
                        their_done = kind == kGoes ? their_done & 0xFF : 1, their_error = GuestText(complaint), g_warnings = 0;
                        return code;
                    };
                    const struct Usual
                    {
                        Native::ScriptMachine& machine;
                        Native::EngineState& state;
                        ~Usual() { machine.Register(u"OurEngine.OurPostProcessManager.Tick", [this_state = &state](Native::NativeCall& call) { Native::TickScreenPictures(call.machine, *this_state, *call.self); }); }
                    } usual{ m_machine, m_engine };
                    std::string why;
                    const int outcome = Both(title, "round " + std::to_string(round) + ", " + Plain(text), kind == kShows ? *info : *engine, round, why, native, original, [&](const Check&, const Differ& differ) {
                        const auto same = [&](const std::string& of, uint32_t a, uint32_t b) {
                            if (a != b)
                                differ(of, std::to_string(a), std::to_string(b));
                        };
                        const auto same_real = [&](const std::string& of, uint32_t at, float b) {
                            if (const float a = std::bit_cast<float>(Read32(at)); a != b)
                                differ(of, std::to_string(a), std::to_string(b));
                        };
                        same("whether it worked", their_done, done);
                        if (their_error != error)
                            differ("what went wrong", Plain(their_error), Plain(error));
                        if (kind == kWhole) // maps are read at once by the original
                            std::erase_if(asked, [](const std::u16string& one) { return !one.ends_with(u"_SF"); });
                        if (kind != kGoes && asked != g_packages_asked)
                            differ("the packages that are to come", g_packages_asked.empty() ? "" : Plain(g_packages_asked[0]), asked.empty() ? "" : Plain(asked[0]));
                        const auto line = [](const std::vector<std::string>& all) {
                            std::string text;
                            for (const std::string& one : all)
                                text += (text.empty() ? "" : ", ") + one;
                            return text;
                        };
                        if (theirs != ours)
                            differ("what happens in it", line(theirs), line(ours));
                        same("notices", uint32_t(notices_there.size()), uint32_t(notices_here.size()));
                        same_real("the game begins in", kReadyIn, turn.ready_in), same_real("a level stays hidden", kHidden, turn.stays_hidden), same_real("looks again in", kLooksIn, turn.looks_in);
                        same("a loaded level is enough", Read32(kEnough), turn.loaded_is_enough), same("the level looked at last", Read32(kLastLevel) == 1 ? 0 : Read32(kLastLevel), uint32_t(turn.last_level)), same("a chapter comes", Read32(kComes), m_engine.chapter.comes);
                        same_real("it still says that it saves", kSaveShows, turn.save_shows), same("the game ends", Read32(kEnds), turn.ends);
                        const auto letters_at = [](uint32_t at) {
                            std::u16string s;
                            for (; at && GuestMemory::Read16(at); at += 2)
                                s += char16_t(GuestMemory::Read16(at));
                            return s;
                        };
                        if (const std::u16string later = letters_at(Read32(kLater)); later != turn.travels_later.first || Read32(kLaterHow) != turn.travels_later.second)
                            differ("where it goes later", Plain(later), Plain(turn.travels_later.first));
                    });
                    g_finer_pictures = true, g_no_films = false, m_engine.loading_films = {}, m_engine.has_package = nullptr, m_engine.load_package = nullptr, m_engine.load_now = nullptr, m_engine.sounds_now = nullptr, m_engine.show_notices = nullptr;
                    m_engine.turn = {}, m_engine.chapter = chapter_before, m_engine.chapter_was_chosen = chosen_before, m_engine.areas_wait = 0;
                    m_engine.hidden_levels.clear(), m_engine.arriving = {}, m_engine.levels_to_show.clear(), m_engine.levels_to_unload.clear(), m_engine.loads = {}, m_engine.clock = {}, m_engine.saved = {}, m_engine.address = {};
                    m_engine.levels = m_levels, m_engine.scene = Read32(Read32(kWorld) + 64), m_engine.world = ObjectFrom(kWorld);
                    std::tie(m_engine.lines, m_engine.brief_lines, m_engine.current, m_engine.subsystems, m_engine.solid, m_engine.bodies, m_engine.solid_scene, m_engine.game_was_loaded, m_engine.map_contents) = rest;
                    good += outcome == 1, bad += outcome == 0, left += outcome < 0;
                    if (outcome < 0)
                        reasons[why]++;
                }
                Report(title, good, bad, left, reasons, functions, compared, untested, wrong, runs, abandoned, missing);
            }
        }
