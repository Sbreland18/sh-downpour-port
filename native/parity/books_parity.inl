        // Part of the class in script_test.cpp: the diary and the shelf that it is on.

        // The diary is opened, looked at and closed, one thing after another. Its film and its pages come and go with it.
        void RunBooks(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            ScriptObject* const shelf = Native::ShelfOf(m_machine, m_engine);
            const Native::DefinitionId managers = m_program.Find(u"OurGameGFx.OurGFxGuiManager");
            ScriptObject* manager = nullptr;
            for (const auto& [at, o] : m_by_address)
                if (o->type && !m_world.IsClassDefault(*o) && m_to_guest.contains(o) && m_to_guest.at(o) == at && m_program.IsA(o->type->id, managers))
                    manager = o;
            ScriptObject* const book = shelf ? Native::FindBook(m_machine, *shelf, m_machine.NameFrom(u"Diary")) : nullptr;
            if (!book || !manager)
                return;
            const uint32_t shelf_at = m_to_guest.at(shelf), book_at = m_to_guest.at(book), manager_at = m_to_guest.at(manager), slots = Read32(shelf_at), book_slots = Read32(book_at);
            constexpr uint32_t kActions = 0x837CC9AC, kPan = 0x837AB34C, kSince = 0x837CFBF0, kLast = 0x837CFBE8, kNext = 0x837CFBE0, kPrepare = 0x82AE8098, kFirstKind = 0x821F2BB8, sounds_turn = 0x829F8E20;
            PPCFunc* const usual_turn = PPC_LOOKUP_FUNC(GuestMemory::Base(), sounds_turn);
            static std::vector<uint32_t> theirs_turns;
            static PPCFunc* prepare = nullptr;
            prepare = PPC_LOOKUP_FUNC(GuestMemory::Base(), kPrepare);
            constexpr const char16_t* kContents[] = { u"None", u"Tips", u"Objectives", u"Notes", u"Mysteries", u"Map" };
            constexpr const char* kDo[] = { "zoomin", "zoomout", "panup", "pandown", "panleft", "panright", "go_left", "go_right", "go_up", "go_down", "prevtab", "nexttab", "relatedrecords", "back" };
            enum What : uint8_t { kTick, kScreens, kOpen, kClose, kNotify, kTurnTo, kDoOne, kZoom, kSetPan, kForbid, kClean };
            struct Step { What what; uint32_t which, value; float seconds, other; };
            constexpr float kSeconds[] = { 0.0f, 0.03f, 0.1f, 0.25f, 0.6f, 5.0f };
            // The saves have hardly anything in the diary, so it gets some of the game's tips and tasks
            const auto part = [&](const char16_t* kind) -> ScriptObject* {
                const auto& all = Native::Field<Native::ScriptArray>(m_machine, *book, u"Contents");
                for (int32_t i = 0; i < all.count; i++)
                    if (ScriptObject* const one = Native::Steps::At(all, i); one && Native::Steps::Is(m_machine, *one, kind))
                        return one;
                return nullptr;
            };
            ScriptObject* const parts[] = { part(u"SHGame.Tips"), part(u"SHGame.Objectives"), part(u"SHGame.Notes") };
            constexpr uint32_t kParts = 3, kNewest[] = { 228, 0, 216 }, kSizes[] = { 16, 36, 8 };
            std::vector<uint32_t> known[kParts];
            if (const uint32_t provider = parts[2] ? Read32(m_to_guest.at(parts[2]) + 224) : 0) // a NotesRecord has 44 bytes, its title at 16
                for (uint32_t i = 0; i < Read32(provider + 64); i++)
                    known[2].push_back(Read32(Read32(provider + 60) + 44 * i + 16));
            for (uint32_t i = 0; i < Read32(kNames + 4); i++)
                for (const auto& [kind, word] : { std::pair{ 0, u"_tip_" }, { 1, u"_objective_" } })
                    if (const std::u16string name = Read32(Read32(kNames) + 4 * i) ? GuestName(i) : std::u16string(); name.find(word) != std::u16string::npos && name.back() >= u'0' && name.back() <= u'9')
                        known[kind].push_back(i);
            struct Filled { uint32_t name; uint8_t is; };
            uint32_t good = 0, bad = 0, left = 0;
            uint64_t seen = 0;
            std::map<std::string, uint32_t> reasons;
            for (uint32_t round = 0; round < m_rounds; round++)
            {
                m_shown = bad ? m_show : 0, g_running = "books", g_arena = kArena;
                m_random.seed(round);
                std::vector<Step> steps;
                for (uint32_t i = 2 + Pick(14); i--;)
                {
                    constexpr What kWhat[] = { kTick, kTick, kTick, kTick, kTick, kScreens, kScreens, kOpen, kOpen, kClose, kNotify, kNotify, kNotify, kTurnTo, kTurnTo, kDoOne, kDoOne, kDoOne, kZoom, kSetPan, kForbid, kClean };
                    const What what = steps.empty() && Pick(8) ? kOpen : kWhat[Pick(uint32_t(std::size(kWhat)))];
                    const uint32_t most = what == kDoOne ? uint32_t(std::size(kDo)) : what == kNotify ? 6 : uint32_t(std::size(kContents));
                    steps.push_back({ (what == kClean || what == kForbid) && Pick(3) ? kTick : what, Pick(most), Pick(2), kSeconds[Pick(uint32_t(std::size(kSeconds)))], float(Pick(25)) / 10.0f - 1.2f });
                }
                m_engine.books = {};
                m_engine.heard.clear();
                if (const uint32_t console = Read32(Read32(0x837A9AFC) + 1116); console)
                {
                    PPCContext& ctx = NewContext(); // which sounds are heard, as 82ABB730 asks for them
                    ctx.r3.u64 = console;
                    if (const uint32_t device = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), Read32(Read32(console) + 312))) ? 0 : ctx.r3.u32)
                        for (uint32_t i = 0; i < Read32(device + 108); i++)
                            if (const uint32_t one = Read32(Read32(device + 104) + 4 * i); one && Read32(one + 12) && Read32(one + 8) && Read32(Read32(one + 8) + 8))
                                if (const auto sound = m_by_address.find(Read32(Read32(one + 8) + 8)); sound != m_by_address.end())
                                    m_engine.heard.push_back(sound->second);
                }
                m_engine.quiet_for_screens = int32_t(Read32(0x8373F870));
                m_engine.books.since = std::bit_cast<float>(Read32(kSince)), m_engine.books.next = int32_t(Read32(kNext));
                m_engine.books.pan = { std::bit_cast<float>(Read32(kPan)), std::bit_cast<float>(Read32(kPan + 4)) };
               
                const auto client_of = [&]() -> ScriptObject* {
                    ScriptObject* const scenery = Native::Field<ScriptObject*>(m_machine, *book, u"Scenery");
                    ScriptObject* const screen = scenery ? Native::Field<ScriptObject*>(m_machine, *scenery, u"Screen") : nullptr;
                    return screen ? Native::Field<ScriptObject*>(m_machine, *screen, u"Client") : nullptr;
                };
                std::vector<Filled> filled[kParts];
                for (uint32_t k = 0; k < kParts; k++)
                    for (uint32_t i = Pick(3) && parts[k] && !known[k].empty() ? 1 + Pick(14) : 0; i--;)
                        filled[k].push_back({ known[k][Pick(uint32_t(known[k].size()))], uint8_t(Pick(3)) });
                const auto record_of = [&](const Step& s) -> uint32_t { // to turn to; the first name is none
                    const auto& contents = Native::Field<Native::ScriptArray>(m_machine, *book, u"Contents");
                    ScriptObject* const content = Native::Steps::At(contents, int32_t(s.which % uint32_t(contents.count)));
                    for (uint32_t k = 0; k < kParts; k++)
                        if (content == parts[k] && !filled[k].empty() && s.other > -0.5f)
                            return filled[k][size_t(s.other * 10 + 5) % filled[k].size()].name;
                    return 0;
                };
                std::vector<uint32_t> turns, sceneries;
                std::vector<ScriptObject*> own_sceneries; // that the diary had
                theirs_turns.clear();
                const auto native = [&] {
                    m_engine.sounds_now = [&](bool on) { turns.push_back(on); };
                    for (uint32_t k = 0; k < kParts; k++)
                        if (const auto& all = filled[k]; !all.empty())
                        {
                            Native::ScriptArray& records = Native::Field<Native::ScriptArray>(m_machine, *parts[k], u"Records");
                            Native::ResizeArray(Native::ElementOf(m_machine, *parts[k], u"Records"), records, 0);
                            Native::ResizeArray(Native::ElementOf(m_machine, *parts[k], u"Records"), records, int32_t(all.size()));
                            for (size_t i = 0; i < all.size(); i++)
                            {
                                const auto fields = [&] { return Native::InList(m_machine, *parts[k], u"Records", records, int32_t(i)); };
                                const ScriptName name = m_machine.NameFrom(GuestName(all[i].name));
                                if (k == 2)
                                    *reinterpret_cast<ScriptName*>(records.data + i * sizeof(ScriptName)) = name;
                                else if (k == 0)
                                    fields().Get<ScriptName>(u"BriefTextID") = fields().Get<ScriptName>(u"FullTextID") = name;
                                else if (const Native::Members one = fields(); true)
                                    one.Get<ScriptName>(u"TitleId") = one.Get<ScriptName>(u"TextID") = name, one.Get<uint8_t>(u"State") = all[i].is, one.Get<int32_t>(u"MaxCount") = int32_t(i % 3), one.Get<bool>(u"bEasy") = one.Get<bool>(u"bNormal") = one.Get<bool>(u"bHard") = true;
                            }
                            Native::Field<bool>(m_machine, *parts[k], u"bDirty") = true;
                            if (kNewest[k])
                                Native::Field<ScriptName>(m_machine, *parts[k], u"LastAddedRecord") = m_machine.NameFrom(GuestName(all.front().name));
                        }
                    const auto note_own = [&] {
                        if (ScriptObject* const one = Native::Field<ScriptObject*>(m_machine, *book, u"Scenery"); one && std::find(own_sceneries.begin(), own_sceneries.end(), one) == own_sceneries.end())
                            own_sceneries.push_back(one);
                    };
                    for (const Step& s : steps)
                    {
                        m_engine.books.last = 1.0e12; // there is time to prepare what nobody looks at
                        ScriptObject* const scenery = Native::Field<ScriptObject*>(m_machine, *book, u"Scenery");
                        note_own();
                        const auto content = m_machine.NameFrom(kContents[s.which % std::size(kContents)]);
                        switch (s.what)
                        {
                        case kTick: Native::TickShelf(m_machine, m_engine, *shelf, s.seconds); break;
                        case kScreens: Native::TickScreens(m_machine, m_engine, *manager, s.seconds); break;
                        case kOpen: Native::AskForBook(m_machine, m_engine, *shelf, book, content); break;
                        case kClose: Native::CloseOnShelf(m_machine, m_engine, *shelf, book); break;
                        case kNotify: Native::HearPages(m_machine, m_engine, *book, uint8_t(s.which)); break;
                        case kTurnTo:
                        {
                            const auto& all = Native::Field<Native::ScriptArray>(m_machine, *book, u"Contents");
                            if (scenery && all.count)
                                Native::OpenBookAt(m_machine, m_engine, *book, reinterpret_cast<ScriptObject**>(all.data)[s.which % uint32_t(all.count)], m_machine.NameFrom(GuestName(record_of(s))), s.value != 0);
                            break;
                        }
                        case kDoOne:
                            if (ScriptObject* const client = client_of())
                                (void)m_machine.AskWith(*client, u"ExecuteAction", std::u16string(kDo[s.which], kDo[s.which] + std::strlen(kDo[s.which])));
                            break;
                        case kZoom:
                            if (scenery)
                                Native::ZoomScenery(m_machine, m_engine, *scenery, s.value != 0);
                            break;
                        case kSetPan:
                            if (scenery)
                                Native::SetPanOffset(m_machine, m_engine, *scenery, { s.other, s.seconds });
                            break;
                        case kForbid: Native::ForbidBook(m_machine, *shelf, m_machine.NameFrom(u"Diary"), s.value != 0); break;
                        case kClean: Native::CleanShelf(m_machine, m_engine, *shelf); break;
                        }
                        note_own();
                    }
                };
                const auto original = [&]() -> uint32_t {
                    PPC_LOOKUP_FUNC(GuestMemory::Base(), sounds_turn) = [](PPCContext& ctx, uint8_t*) { theirs_turns.push_back(ctx.r4.u32 & 0xFF); };
                    PPC_LOOKUP_FUNC(GuestMemory::Base(), kPrepare) = [](PPCContext& ctx, uint8_t* base) {
                        const uint64_t later = std::bit_cast<uint64_t>(1.0e12);
                        Write32(kLast, uint32_t(later >> 32)), Write32(kLast + 4, uint32_t(later));
                        prepare(ctx, base);
                    };
                    uint32_t code = 0;
                    const auto note = [&] {
                        if (const uint32_t one = Read32(book_at + 76); one && std::find(sceneries.begin(), sceneries.end(), one) == sceneries.end())
                            sceneries.push_back(one);
                    };
                    for (uint32_t k = 0; k < kParts; k++)
                        if (const auto& all = filled[k]; !all.empty())
                        {
                            const uint32_t at = m_to_guest.at(parts[k]), size = kSizes[k], count = uint32_t(all.size());
                            Write32(at + 204, 0), Write32(at + 208, count), Write32(at + 212, count);
                            PPCContext& ctx = NewContext();
                            ctx.r3.u64 = at + 204, ctx.r4.u64 = count, ctx.r5.u64 = size;
                            if ((code = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), 0x8230EDA0))))
                                return code;
                            for (uint32_t i = 0; i < count; i++)
                            {
                                const uint32_t one = Read32(at + 204) + i * size;
                                for (uint32_t w = 0; w < size; w += 4)
                                    Write32(one + w, 0);
                                Write32(one, all[i].name);
                                if (k != 2)
                                    Write32(one + 8, all[i].name);
                                if (k == 1)
                                    Write32(one + 24, i % 3), Write32(one + 28, 0xE0000000), GuestMemory::Base()[one + 32] = all[i].is;
                            }
                            Write32(at + 136, Read32(at + 136) | 0x80000000);
                            if (kNewest[k])
                                Write32(at + kNewest[k], all.front().name), Write32(at + kNewest[k] + 4, 0);
                        }
                    for (const Step& s : steps)
                    {
                        PPCContext& ctx = NewContext();
                        ctx.r3.u64 = shelf_at;
                        const uint32_t scenery = Read32(book_at + 76);
                        note();
                        const uint64_t content = uint64_t(GuestIndex(kContents[s.which % std::size(kContents)])) << 32;
                        uint32_t table = slots, slot = 0;
                        const auto of = [&](uint32_t object, uint32_t what) { ctx.r3.u64 = object, table = Read32(object), slot = what; };
                        switch (s.what)
                        {
                        case kTick: slot = 296, ctx.f1.f64 = s.seconds; break;
                        case kScreens: of(manager_at, 284), ctx.f1.f64 = s.seconds; break;
                        case kOpen: slot = 312, ctx.r4.u64 = uint64_t(Read32(book_at + 60)) << 32 | Read32(book_at + 64), ctx.r5.u64 = content; break;
                        case kClose: slot = 316, ctx.r4.u64 = uint64_t(Read32(book_at + 60)) << 32 | Read32(book_at + 64); break;
                        case kNotify:
                        {
                            const uint32_t notify = Allocate(128);
                            GuestMemory::Base()[notify + 64] = uint8_t(s.which);
                            of(book_at, 292), ctx.r4.u64 = notify;
                            break;
                        }
                        case kTurnTo:
                            if (scenery && Read32(book_at + 96))
                                of(book_at, 288), ctx.r4.u64 = Read32(Read32(book_at + 92) + 4 * (s.which % Read32(book_at + 96))), ctx.r5.u64 = uint64_t(record_of(s)) << 32, ctx.r6.u64 = s.value;
                            break;
                        case kDoOne:
                            if (const uint32_t screen = scenery ? Read32(scenery + 144) : 0; screen && Read32(screen + 104))
                            {
                                const uint32_t text = Allocate(12), size = uint32_t(std::strlen(kDo[s.which]) + 1), letters = Allocate(size * 2);
                                for (uint32_t i = 0; i < size; i++)
                                    GuestMemory::Base()[letters + 2 * i] = 0, GuestMemory::Base()[letters + 2 * i + 1] = uint8_t(kDo[s.which][i]);
                                Write32(text, letters), Write32(text + 4, size), Write32(text + 8, size);
                                of(Read32(screen + 104), 372), ctx.r4.u64 = text;
                            }
                            break;
                        case kZoom:
                            if (scenery)
                                of(scenery, 296), ctx.r4.u64 = s.value;
                            break;
                        case kSetPan:
                            if (scenery)
                                of(scenery, 308), ctx.f1.f64 = s.other, ctx.f2.f64 = s.seconds;
                            break;
                        case kForbid: slot = 324, ctx.r4.u64 = uint64_t(Read32(book_at + 60)) << 32 | Read32(book_at + 64), ctx.r5.u64 = s.value; break;
                        case kClean: slot = 288; break;
                        }
                        if (slot)
                            code = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), Read32(table + slot)));
                        note();
                        if (code)
                            break;
                    }
                    // What is done and waits has the numbers of page actions here, their addresses there. They stay when the action is gone.
                    for (size_t which = 0; which < std::min(sceneries.size(), own_sceneries.size()); which++)
                    {
                        const uint32_t scenery = sceneries[which];
                        ScriptObject* const own = own_sceneries[which];
                        const auto number = [&](uint32_t at, int32_t ours) {
                            const auto& actions = m_engine.books.actions;
                            const auto place = std::find_if(actions.begin(), actions.end(), [&](const auto& one) { return one.id == ours; }) - actions.begin();
                            const uint32_t count = Read32(kActions + 4);
                            uint32_t there = 0;
                            while (there < count && Read32(Read32(kActions) + 4 * there) != Read32(at))
                                there++;
                            if (Read32(at) && ours && (size_t(place) == actions.size() ? there == count : there == uint32_t(place)))
                                Write32(at, uint32_t(ours));
                        };
                        const auto page = [](const Native::Members& action) { return action.Inside(u"UserData").Get<int32_t>(u"Dummy"); };
                        number(scenery + 156 + 12, page(Native::Inside(m_machine, *own, u"CurrentAction")));
                        const auto& all = Native::Field<Native::ScriptArray>(m_machine, *own, u"PendingActions");
                        for (uint32_t i = 0; i < Read32(scenery + 180) && i < uint32_t(all.count); i++)
                            number(Read32(scenery + 176) + 32 * i + 12, page(Native::InList(m_machine, *own, u"PendingActions", all, int32_t(i)).Inside(u"Action")));
                    }
                    return code;
                };
                const auto results = [&](const Check&, const Differ& differ) {
                    const auto& ours = m_engine.books.actions;
                    if (turns != theirs_turns)
                        differ("turns of the sounds", std::to_string(theirs_turns.size()), std::to_string(turns.size()));
                    const auto kinds = [](const auto& all) {
                        std::string out;
                        for (const auto& [kind, begun] : all)
                            out += std::format("{}{} ", kind, begun ? "+" : "");
                        return out;
                    };
                    std::vector<std::pair<uint32_t, bool>> theirs, mine;
                    for (uint32_t i = 0; i < Read32(kActions + 4); i++)
                        if (const uint32_t one = Read32(Read32(kActions) + 4 * i))
                            theirs.push_back({ (Read32(one) - kFirstKind) / 8, Read32(one + 16) == 1 });
                    for (const auto& one : ours)
                        mine.push_back({ uint32_t(one.kind), one.begun == 1 });
                    seen += ours.size();
                    if (kinds(theirs) != kinds(mine))
                        differ("page actions", kinds(theirs), kinds(mine));
                    for (uint32_t i = 0; i < 2; i++)
                        if (Read32(kPan + 4 * i) != std::bit_cast<uint32_t>(m_engine.books.pan[i]))
                            differ("where one looks", std::to_string(std::bit_cast<float>(Read32(kPan + 4 * i))), std::to_string(m_engine.books.pan[i]));
                    if (int32_t(Read32(kNext)) != m_engine.books.next)
                        differ("the content that gets ready next", std::to_string(int32_t(Read32(kNext))), std::to_string(m_engine.books.next));
                };
                std::string why, shown = "round " + std::to_string(round) + ":";
                for (const Step& s : steps)
                    shown += std::format(" {}({},{},{},{})", int(s.what), s.which, s.value, s.seconds, s.other);
                const int outcome = Both("books", shown, *shelf, round, why, native, original, results);
                PPC_LOOKUP_FUNC(GuestMemory::Base(), kPrepare) = prepare;
                PPC_LOOKUP_FUNC(GuestMemory::Base(), sounds_turn) = usual_turn, m_engine.sounds_now = nullptr;
                m_engine.books = {}, m_engine.heard.clear();
                good += outcome == 1, bad += outcome == 0, left += outcome < 0;
                if (outcome < 0)
                    reasons[why]++;
            }
            if (m_list)
                std::printf("books: %llu page actions at the end; %zu tips, %zu tasks and %zu notes known\n", static_cast<unsigned long long>(seen), known[0].size(), known[1].size(), known[2].size());
            Report("books", good, bad, left, reasons, functions, compared, untested, wrong, runs, abandoned, missing);
        }
