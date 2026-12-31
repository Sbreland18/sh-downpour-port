        // Part of the class in script_test.cpp: the pages of the main menu and of the pause menu.

        // Saved games that a comparison makes on both sides: natively first, and then the same ones in the original
        struct SavesMade
        {
            std::vector<ScriptObject*> made;
            std::vector<uint32_t> seeds; // one for each; the last one may be the one that was saved last
            bool last = false;
        };
        static constexpr const char16_t* kSaveParts[] = { u"save_type", u"save_timestamp", u"save_guid", u"save_map", u"save_name", u"save_path", u"save_path_short", u"save_elapsed", u"branch_id", u"branch_base", u"difficulty_game", u"difficulty_puzzle", u"gamestats_keys", u"gamestats_values" };
        void MakeSaves(SavesMade& saves, ScriptObject& manager)
        {
            saves.made.clear();
            ScriptObject& list = *m_machine.Use(Native::Field<ScriptObject*>(m_machine, manager, u"Savelist"));
            for (const uint32_t seed : saves.seeds)
            {
                std::mt19937 random(seed);
                const auto pick = [&](uint32_t n) { return uint32_t(random() % n); };
                ScriptObject& one = Native::NewSaveDetails(m_machine, list);
                const auto text = [&](const char16_t* name) -> std::u16string& { return Native::Field<std::u16string>(m_machine, one, name); };
                Native::Field<uint8_t>(m_machine, one, u"save_type") = uint8_t(pick(5) ? 0 : pick(3));
                const Native::Members when = Native::Inside(m_machine, one, u"save_timestamp");
                when.Get<int32_t>(u"Year") = int32_t(2010 + pick(3)), when.Get<int32_t>(u"Month") = int32_t(1 + pick(12)), when.Get<int32_t>(u"Day") = int32_t(1 + pick(28));
                when.Get<int32_t>(u"Hour") = int32_t(pick(24)), when.Get<int32_t>(u"Minute") = int32_t(pick(60)), when.Get<int32_t>(u"Second") = int32_t(pick(3));
                constexpr const char16_t *kMaps[] = { u"00_PE_Diner", u"00_pe_monastery", u"Nowhere", u"" }, *kNames[] = { u"diner_buscrash", u"QUICKSAVE", u"monastery_start", u"some, thing" };
                const std::u16string number = m_world.Names().Text(m_machine.NameFrom(std::u16string(1, char16_t(u'0' + pick(8)))));
                text(u"save_map") = kMaps[pick(4)], text(u"save_name") = kNames[pick(4)], text(u"save_guid") = u"guid" + number;
                text(u"save_path_short") = u"2012010101010" + number, text(u"save_path") = u"save:\\" + text(u"save_path_short");
                Native::Field<float>(m_machine, one, u"save_elapsed") = float(pick(400000)) * 0.37f;
                Native::Field<int32_t>(m_machine, one, u"branch_id") = int32_t(pick(4)), text(u"branch_base") = pick(2) ? u"" : u"guid1";
                Native::Field<int32_t>(m_machine, one, u"difficulty_game") = int32_t(pick(5)) - 1, Native::Field<int32_t>(m_machine, one, u"difficulty_puzzle") = int32_t(pick(5)) - 1;
                constexpr const char16_t *kKeys[] = { u"player.health", u"Player.Progress", u"player.progress" }, *kValues[] = { u"12.5", u"49.4999", u"130", u"-3", u"", u"99.5" };
                const int32_t count = int32_t(pick(4));
                for (const char16_t* const name : { u"gamestats_keys", u"gamestats_values" })
                {
                    ScriptArray& all = Native::Field<ScriptArray>(m_machine, one, name);
                    Native::ResizeArray(Native::ElementOf(m_machine, one, name), all, count);
                    for (int32_t i = 0; i < count; i++)
                        reinterpret_cast<std::u16string*>(all.data)[i] = name[10] == u'k' ? kKeys[pick(3)] : kValues[pick(6)];
                }
                Native::Steps::Append(m_machine, list, u"List", &one);
                saves.made.push_back(&one);
            }
            if (saves.last && !saves.made.empty())
                Native::Field<ScriptObject*>(m_machine, manager, u"LastSaveDetails") = saves.made.back();
        }
        uint32_t MakeSavesOfOriginal(const SavesMade& saves, ScriptObject& manager)
        {
            constexpr uint32_t kMake = 0x82375448, kErrors = 0x837906FC, kList = 60;
            const uint32_t at = m_to_guest.at(&manager), list = Read32(at + 156), before = Read32(list + kList + 4);
            const auto& kind = m_program.Find(u"SHGame.SHGameSaveDetails");
            const uint32_t all = Allocate(4 * (before + uint32_t(saves.made.size())) + 64);
            for (uint32_t i = 0; i < before; i++)
                Write32(all + 4 * i, Read32(Read32(list + kList) + 4 * i));
            uint32_t count = before;
            for (ScriptObject* const one : saves.made)
            {
                PPCContext& ctx = NewContext();
                ctx.r3.u64 = m_to_guest.at(m_world.Refer(kind.package, kind.object)), ctx.r4.u64 = list, ctx.r5.u64 = ctx.r6.u64 = ctx.r7.u64 = 0, ctx.r8.u64 = Read32(kErrors), ctx.r9.s64 = -1, ctx.r10.u64 = 0;
                if (const uint32_t failed = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), kMake)))
                    return failed;
                const uint32_t made = ctx.r3.u32;
                for (const char16_t* const name : kSaveParts)
                {
                    const ObjectVariable& v = *one->type->by_name.at({ m_world.Names().Index(name), 0 });
                    Export(v, one->data + v.offset, made + Guest(v).offset);
                }
                Write32(all + 4 * count++, made);
            }
            Write32(list + kList, all), Write32(list + kList + 4, count), Write32(list + kList + 8, count);
            if (saves.last && count > before)
                Write32(at + 148, Read32(all + 4 * (count - 1)));
            return 0;
        }

        // Which sounds are heard now, as the original keeps them. 82ABB730 and 82AC5008
        void HearAsOriginal()
        {
            m_engine.heard.clear();
            const uint32_t console = Read32(Read32(0x837A9AFC) + 1116);
            if (!console)
                return;
            PPCContext& ctx = NewContext();
            ctx.r3.u64 = console;
            if (const uint32_t device = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), Read32(Read32(console) + 312))) ? 0 : ctx.r3.u32)
                for (uint32_t i = 0; i < Read32(device + 108); i++)
                    if (const uint32_t one = Read32(Read32(device + 104) + 4 * i); one && Read32(one + 12) && Read32(one + 8) && Read32(Read32(one + 8) + 8))
                        if (const auto sound = m_by_address.find(Read32(Read32(one + 8) + 8)); sound != m_by_address.end())
                            m_engine.heard.push_back(sound->second);
        }
        std::u16string AskText(ScriptObject& o, const char16_t* name, int32_t value) // a function that gives a text for a number
        {
            const Native::ScriptFunction& f = *m_machine.FindFunction(o, m_machine.NameFrom(name));
            std::vector<std::byte> block(f.type->size);
            std::memcpy(block.data() + f.parameters.at(0)->offset, &value, sizeof value);
            std::u16string text;
            m_machine.Call(o, f, block.data(), reinterpret_cast<std::byte*>(&text));
            return text;
        }
        ScriptObject* NewerDialog(ScriptObject* before, int32_t& most) // of those that opened: the one with the highest number in its name
        {
            const Native::DefinitionId kind = m_program.Find(u"SHGame.SHModalDialog");
            ScriptObject* found = before;
            for (const ScriptObject& o : m_world.Made())
                if (o.type && m_program.IsA(o.type->id, kind) && !m_world.IsClassDefault(o) && (Native::Inside(m_machine, const_cast<ScriptObject&>(o), u"ObjectFlags").Get<uint32_t>(u"B") & 0x4000))
                {
                    const std::string name = Plain(m_machine.NameOf(&o));
                    if (const int32_t number = std::stoi(name.substr(name.rfind('_') + 1)); number > most)
                        most = number, found = const_cast<ScriptObject*>(&o);
                }
            return found;
        }

        // The menu is opened, goes from page to page and back, is asked for the settings and changes them, one thing after another
        void RunMenu(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            const Native::DefinitionId managers = m_program.Find(u"OurGameGFx.OurGFxGuiManager"), menus = m_program.Find(u"SHGame.GuiScreen_Frontend"), films = m_program.Find(u"GFxUI.GFxMoviePlayer");
            ScriptObject* manager = nullptr;
            std::vector<ScriptObject*> kinds;
            std::set<uint32_t> calls; // the original's functions that call a film's
            for (const auto& [at, o] : m_by_address)
                if (o->type && m_to_guest.contains(o) && m_to_guest.at(o) == at)
                {
                    if (m_program.IsA(o->type->id, films))
                        calls.insert(Read32(Read32(at) + 400));
                    if (m_world.IsClassDefault(*o))
                        continue;
                    if (m_program.IsA(o->type->id, managers))
                        manager = o;
                    else if (m_program.IsA(o->type->id, menus) && o->path.find(u"GuiManager") == std::u16string::npos)
                        kinds.push_back(o);
                }
            if (!manager || kinds.empty() || calls.size() != 1)
                return;
            const uint32_t manager_at = m_to_guest.at(manager), invoke = *calls.begin();
            std::vector<std::u16string> pages{ u"Nothing", u"" };
            for (ScriptObject* const kind : kinds)
                if (ScriptObject* const client = Native::Field<ScriptObject*>(m_machine, *kind, u"Client"))
                {
                    const auto& all = Native::Field<Native::ScriptArray>(m_machine, *client, u"Screens");
                    for (int32_t i = 0; i < all.count; i++)
                    {
                        const Native::Members page = Native::InList(m_machine, *client, u"Screens", all, i);
                        const ScriptName alias = page.Get<ScriptName>(u"Alias");
                        ScriptObject* const info = page.Get<ScriptObject*>(u"MovieInfo");
                        pages.push_back(alias != ScriptName{} || !info ? m_world.Names().Text(alias) : m_machine.NameOf(info));
                    }
                }
            static PPCFunc* usual = nullptr;
            const uint32_t sounds_turn = 0x829F8E20;
            PPCFunc* const usual_turn = PPC_LOOKUP_FUNC(GuestMemory::Base(), sounds_turn);
            static std::vector<uint32_t> their_turns;
            static std::vector<std::string> theirs;
            usual = PPC_LOOKUP_FUNC(GuestMemory::Base(), invoke);
            enum What : uint8_t { kTick, kOpen, kClose, kPage, kBack, kClean, kAsk, kSet, kGame, kDialog };
            struct Step { What what; uint32_t which; int32_t value; float seconds; };
            // Function of the client, its place in the original and what it is given: a number, two, or a fraction
            struct Change { const char16_t* name; uint32_t slot; uint8_t given; };
            constexpr std::pair<const char16_t*, uint32_t> kQuestions[] = { { u"LoadSettings", 396 }, { u"GetGameDifficulties", 408 }, { u"GetAdventureDifficulties", 412 }, { u"GetLanguages", 404 }, { u"GetDateTimeFormating", 416 }, { u"CanContinueGame", 512 }, { u"CollectGameStats", 376 }, { u"CollectMapList", 372 }, { u"CollectSaves", 516 }, { u"CollectItems", 536 } };
            constexpr Change kChanges[] = { { u"SetDifficulties", 424, 2 }, { u"SetDisplaySettings", 428, 0 }, { u"SetInvertAxis", 432, 2 }, { u"SetSubtitlesEnabled", 440, 1 }, { u"SetTipsEnabled", 444, 1 }, { u"SetHintsEnabled", 448, 1 },
                { u"SetHighlightingEnabled", 452, 1 }, { u"SetThreeDeeMode", 456, 1 }, { u"SetEyeSeparation", 460, 0 } };
            // What the menu does about games: a function without anything, with a flag, a number, or the name of a file
            enum Given : uint8_t { kNothing, kFlag, kNumber, kFile };
            struct Deed { const char16_t* name; uint32_t slot; Given given; };
            constexpr Deed kDeeds[] = { { u"GotoMainMenu", 480, kFlag }, { u"GotoMainMenuCallback", 484, kNumber }, { u"CreateNewGame", 488, kFile }, { u"CreateNewGameCallback", 492, kNumber }, { u"LoadGame", 496, kFile },
                { u"LoadGameCallback", 500, kNumber }, { u"DeleteSave", 504, kFile }, { u"DeleteSaveCallback", 508, kNumber }, { u"ContinueGame", 520, kNothing }, { u"QuickLoad", 528, kNothing }, { u"QuickSave", 532, kNothing },
                { u"AllowAllGamepads", 540, kFlag }, { u"AllowAssignGamepad", 544, kNothing }, { u"DisplayImage", 560, kNumber }, { u"SetLanguage", 420, kNumber } };
            constexpr uint32_t kQuickSave = 10;
            constexpr const char16_t *kFiles[] = { u"", u"nothing", u"20120101010100", u"20120101010101", u"20120101010102", u"20120101010103", u"20120101010104", u"20120101010105" };
            constexpr const char16_t* kAnswers[] = { u"action_0", u"action_0", u"action_0", u"action_1", u"action_7", u"action", u"action_" };
            constexpr uint32_t kLanguages = 0x837CC884, kChoice = 0x837CC890, kMade = 0x83745C44, kBranch = 0x837CE514, kBase = 0x837CE518, kLoaded = 0x837ABDF8, kChosen = 0x837ABD30; // -31875:-14204, -14192, -31884:23620, …
            const uint32_t engine = Read32(0x837A9AFC), loading_slot = Read32(engine) + 428;
            const uint32_t loading = Read32(loading_slot), person = m_to_guest.at(Native::FirstPlayer(m_machine, m_engine)), command = Read32(Read32(person) + 288);
            PPCFunc* const usual_loading = PPC_LOOKUP_FUNC(GuestMemory::Base(), loading);
            PPCFunc* const usual_command = PPC_LOOKUP_FUNC(GuestMemory::Base(), command);
            PPCFunc* const usual_status = PPC_LOOKUP_FUNC(GuestMemory::Base(), 0x829E7C48);
            const uint32_t local = Read32(person + 880), view = local ? Read32(local + 100) : 0;
            ScriptObject* const keys_of_films = view ? NativeAt(Read32(view + 248)) : nullptr;
            static std::vector<std::string> their_deeds;
            constexpr float kSeconds[] = { 0.0f, 0.03f, 0.1f, 0.25f, 0.6f, 5.0f };
            m_engine.memories = Memories(); // `Replant` does so only after a run
            uint32_t good = 0, bad = 0, left = 0;
            uint64_t told = 0, turned = 0, did = 0;
            std::map<std::string, uint32_t> reasons;
            for (uint32_t round = 0; round < m_rounds; round++)
            {
                m_shown = bad >= 3 ? m_show : 0, g_running = "menu", g_arena = kArena;
                m_random.seed(round);
                std::vector<Step> steps;
                for (uint32_t i = 3 + Pick(16); i--;)
                {
                    constexpr What kWhat[] = { kTick, kTick, kTick, kTick, kTick, kTick, kOpen, kClose, kPage, kPage, kPage, kPage, kBack, kBack, kClean, kAsk, kAsk, kSet, kSet, kGame, kGame, kGame, kGame, kGame, kDialog, kDialog, kDialog, kDialog };
                    What what = steps.empty() ? kOpen : steps.size() < 3 ? kTick : kWhat[Pick(uint32_t(std::size(kWhat)))];
                    if ((what == kClose || what == kClean) && Pick(3))
                        what = kTick;
                    const uint32_t most = what == kPage ? uint32_t(pages.size()) : what == kAsk ? uint32_t(std::size(kQuestions)) : what == kSet ? uint32_t(std::size(kChanges)) : what == kGame ? uint32_t(std::size(kDeeds)) : what == kDialog ? 8 : uint32_t(kinds.size());
                    steps.push_back({ what, Pick(most), int32_t(Pick(4)) - 1, kSeconds[steps.size() < 3 ? 5 : Pick(uint32_t(std::size(kSeconds)))] });
                }
                const bool signed_in = Pick(8) != 0;
                const bool busy = Pick(3) == 0; // the game is just being saved
                for (Step& s : steps)
                    if (s.what == kGame)
                        s.which = s.which == kQuickSave && !busy ? kQuickSave - 2 : s.which, s.value = kDeeds[s.which].given == kFile ? int32_t(Pick(uint32_t(std::size(kFiles)))) : s.value;
                    else if (s.what == kDialog)
                        s.value = int32_t(Pick(uint32_t(std::size(kAnswers))));
                std::vector<std::string> ours, deeds;
                std::u16string their_setting;
                std::vector<uint32_t> turns;
                theirs.clear(), their_turns.clear(), their_deeds.clear(), g_dialog = 0;
                HearAsOriginal();
                const bool was_loaded = m_engine.game_was_loaded, was_chosen = m_engine.chapter_was_chosen;
                const uint32_t announced = Read32(kLanguages + 4);
                std::vector<std::u16string> languages;
                for (uint32_t i = 0; i < announced; i++)
                    languages.push_back(TextAt(Read32(kLanguages) + 12 * i));
                g_own_files = Pick(5) != 0;
                SavesMade saves;
                saves.last = Pick(2) != 0;
                for (uint32_t i = Pick(3) ? Pick(7) : 0; i--;)
                    saves.seeds.push_back(round * 16 + i);
                ScriptObject* const saver = Native::SaveManager(m_machine, m_engine);
                const auto native = [&] {
                    if (saver)
                        MakeSaves(saves, *saver), Native::Field<bool>(m_machine, *saver, u"SaveInProgress") = busy;
                    m_engine.setting_texts.clear(), m_engine.menu_languages = languages;
                    m_engine.menu_choice = GuestText(kChoice), m_engine.dialogs_made = int32_t(Read32(kMade));
                    m_engine.saved.branch = int32_t(Read32(kBranch)), m_engine.saved.branch_base = GuestText(kBase);
                    if (!signed_in)
                        m_engine.signed_in[0] = Native::EngineState::SignedIn::Nobody;
                    Native::FilmsOf(m_engine).interaction = keys_of_films;
                    ScriptObject* dialog = nullptr;
                    int32_t highest = -1;
                    bool shown_now = false;
                    m_engine.loading_films.show = [&](const std::u16string&) {
                        if (!std::exchange(shown_now, true))
                            deeds.push_back("loading");
                        return false;
                    };
                    m_engine.saved.go_to = [&](const std::u16string& to) { deeds.push_back("LocalTravel " + Plain(to)); };
                    m_engine.saved.fetch = [&](const std::u16string& which) { deeds.push_back("fetch " + Plain(which)); };
                    m_engine.saved.silence = [&](bool) { deeds.push_back("silence"); };
                    m_engine.saved.is_own = [](const std::u16string&) { return g_own_files; };
                    m_engine.sounds_now = [&](bool on) { turns.push_back(on); };
                    Native::FilmsOf(m_engine).overhear = [&](const std::u16string& function, std::span<const Native::Flash::Value> values) {
                        std::string all = Plain(function) + ":";
                        for (const auto& v : values)
                            all += v.IsText() ? " '" + Plain(*v.text) + "'" : std::format(" {}", v.number);
                        ours.push_back(all);
                    };
                    for (const Step& s : steps)
                    {
                        shown_now = false;
                        dialog = NewerDialog(dialog, highest);
                        if (s.what == kDialog)
                        {
                            if (!dialog || dialog->pending_kill) // nobody asks one that is closed
                                continue;
                            switch (s.which)
                            {
                            case 0: m_machine.Tell(*dialog, u"GetData", s.value); break;
                            case 1: deeds.push_back("button " + Plain(AskText(*dialog, u"GetActionInfo", s.value))); break;
                            case 2: m_machine.Tell(*dialog, u"CloseAsync"); break;
                            case 3: m_machine.Tell(*dialog, u"PostAdvance", 0.1f); break;
                            case 4: m_machine.Tell(*dialog, u"Clean"); break;
                            default: m_machine.Tell(*dialog, u"SetResult", std::u16string(kAnswers[s.value]));
                            }
                            continue;
                        }
                        ScriptObject* client = nullptr;
                        const auto& pile = Native::Field<Native::ScriptArray>(m_machine, *manager, u"Screens");
                        for (int32_t i = 0; i < pile.count; i++)
                            if (ScriptObject* const screen = Native::InList(m_machine, *manager, u"Screens", pile, i).Get<ScriptObject*>(u"Screen"); screen && m_program.IsA(screen->type->id, menus))
                                client = Native::Field<ScriptObject*>(m_machine, *screen, u"Client");
                        const auto ask = [&](const char16_t* name, auto... values) { m_machine.Tell(*client, name, values...); };
                        switch (s.what)
                        {
                        case kTick: Native::TickScreens(m_machine, m_engine, *manager, s.seconds); break;
                        case kOpen: Native::OpenScreen(m_machine, m_engine, *manager, kinds[s.which], nullptr); break;
                        case kClose: Native::CloseScreen(m_machine, m_engine, *manager, kinds[s.which], s.value > 0); break;
                        default:
                            if (!client)
                                break;
                            if (s.what == kPage)
                                Native::ShowMenuPage(m_machine, m_engine, *client, m_machine.NameFrom(pages[s.which])), turned++;
                            else if (s.what == kBack)
                                Native::LeaveMenuPage(m_machine, m_engine, *client);
                            else if (s.what == kClean)
                                ask(u"Clean");
                            else if (s.what == kAsk)
                            {
                                if (s.which < std::size(kQuestions) - 2)
                                    ask(kQuestions[s.which].first, s.value);
                                else // these are also given a text
                                    ask(kQuestions[s.which].first, s.value, std::u16string(s.seconds < 0.2f ? u"collectibles" : u"gallery"));
                            }
                            else if (s.what == kGame)
                                switch (const Deed& one = kDeeds[s.which]; one.given)
                                {
                                case kNothing: ask(one.name); break;
                                case kFlag: ask(one.name, s.value > 0); break;
                                case kNumber: ask(one.name, s.value); break;
                                case kFile: ask(one.name, std::u16string(kFiles[s.value])); break;
                                }
                            else if (const Change& one = kChanges[s.which]; one.given == 0)
                                ask(one.name, s.seconds);
                            else if (one.given == 1)
                                ask(one.name, s.value);
                            else
                                ask(one.name, s.value & 3, (s.value + 1) & 3);
                        }
                    }
                };
                const auto original = [&]() -> uint32_t {
                    if (saver)
                        if (const uint32_t failed = MakeSavesOfOriginal(saves, *saver))
                            return failed;
                    if (saver)
                        Write32(m_to_guest.at(saver) + 104, (Read32(m_to_guest.at(saver) + 104) & ~0x10000000u) | (busy ? 0x10000000u : 0));
                    if (!signed_in)
                        PPC_LOOKUP_FUNC(GuestMemory::Base(), 0x829E7C48) = [](PPCContext& ctx, uint8_t*) { ctx.r3.u64 = 0; };
                    PPC_LOOKUP_FUNC(GuestMemory::Base(), loading) = [](PPCContext&, uint8_t*) { their_deeds.push_back("loading"); };
                    PPC_LOOKUP_FUNC(GuestMemory::Base(), command) = [](PPCContext& ctx, uint8_t* base) { // a text comes back
                        their_deeds.push_back(Plain(TextAt(ctx.r5.u32)));
                        std::memset(base + ctx.r3.u32, 0, 12);
                    };
                    PPC_LOOKUP_FUNC(GuestMemory::Base(), sounds_turn) = [](PPCContext& ctx, uint8_t*) { their_turns.push_back(ctx.r4.u32 & 0xFF); };
                    const uint32_t files = ReaderForOriginal();
                    PPC_LOOKUP_FUNC(GuestMemory::Base(), 0x8302FE08) = [](PPCContext& ctx, uint8_t*) { ctx.r3.u64 = g_own_files; }; // 68: whether a file was made by who plays
                    Write32(Read32(files) + 68, 0x8302FE08), Write32(0x83790190, files);
                    PPC_LOOKUP_FUNC(GuestMemory::Base(), invoke) = [](PPCContext& ctx, uint8_t* base) {
                        if (Read32(ctx.r4.u32 + 60)) // the film is there
                        {
                            const uint32_t list = Read32(ctx.r6.u32), count = Read32(ctx.r6.u32 + 4);
                            std::string all = Plain(TextAt(ctx.r5.u32)) + ":";
                            for (uint32_t i = 0; i < count; i++)
                                switch (const uint32_t one = list + 24 * i; GuestMemory::Base()[one])
                                {
                                case 2: all += std::format(" {}", double(std::bit_cast<float>(Read32(one + 8)))); break;
                                case 3: all += " '" + Plain(TextAt(one + 12)) + "'"; break;
                                default: all += std::format(" kind {}", GuestMemory::Base()[one]);
                                }
                            theirs.push_back(all);
                        }
                        usual(ctx, base);
                    };
                    const auto give = [&](const std::u16string& name) {
                        const uint32_t text = Allocate(12), size = name.empty() ? 0 : uint32_t(name.size() + 1), letters = Allocate(size * 2 + 2);
                        for (uint32_t i = 0; i < size; i++)
                            GuestMemory::Base()[letters + 2 * i] = uint8_t(name.c_str()[i] >> 8), GuestMemory::Base()[letters + 2 * i + 1] = uint8_t(name.c_str()[i]);
                        Write32(text, size ? letters : 0), Write32(text + 4, size), Write32(text + 8, size);
                        return text;
                    };
                    // The text of setting 54 is somewhere else on each side: as in RunSavedGames
                    ScriptObject* const settings = Native::SettingsOfPlayer(m_machine, m_engine);
                    uint32_t last_saved = 0, before = 0;
                    if (settings)
                    {
                        const uint32_t of = m_to_guest.at(settings) + 64;
                        for (uint32_t i = 0; i < Read32(of + 4) && !last_saved; i++)
                            if (Read32(Read32(of) + 24 * i + 4) == 54)
                                last_saved = Read32(of) + 24 * i + 16, before = Read32(last_saved);
                    }
                    PPC_LOOKUP_FUNC(GuestMemory::Base(), 0x8302FF44) = [](PPCContext& ctx, uint8_t* base) { // 60: whom it asks to read a file
                        const std::string path = Plain(TextAt(ctx.r4.u32));
                        their_deeds.push_back("fetch " + path.substr(path.find_last_of("\\/") + 1));
                        const uint32_t one = Allocate(332);
                        std::memcpy(base + one, base + ctx.r3.u32, 332), ctx.r3.u64 = one;
                    };
                    Write32(Read32(files) + 60, 0x8302FF44);
                    g_asked = {}, g_no_maps = true;
                    const struct Ended { ~Ended() { g_no_maps = false; } } ended;
                    const auto finish = [&] {
                        if (last_saved && Read32(last_saved) != before)
                        {
                            for (uint32_t at = Read32(last_saved); GuestMemory::Read16(at); at += 2)
                                their_setting += char16_t(GuestMemory::Read16(at));
                            Write32(last_saved, before);
                        }
                    };
                    for (const Step& s : steps)
                    {
                        if (s.what == kDialog)
                        {
                            if (!g_dialog || Read32(g_dialog + 8) & 0x20000000)
                                continue;
                            PPCContext& ctx = NewContext();
                            ctx.r3.u64 = g_dialog, ctx.r4.s64 = s.value;
                            const auto slot = [&](uint32_t n) { return Read32(Read32(g_dialog) + n); };
                            uint32_t function = 0, text = 0;
                            switch (s.which)
                            {
                            case 0: function = slot(428); break;
                            case 1: function = slot(432), text = Allocate(12), ctx.r3.u64 = text, ctx.r4.u64 = g_dialog, ctx.r5.s64 = s.value; break;
                            case 2: function = 0x82AEBFA0; break;
                            case 3: function = 0x82AEBF80, ctx.f1.f64 = 0.1f; break;
                            case 4: function = slot(436); break;
                            default: function = 0x82AEC040, ctx.r4.u64 = give(kAnswers[s.value]);
                            }
                            if (const uint32_t code = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), function)))
                                return code;
                            if (text)
                                their_deeds.push_back("button " + Plain(TextAt(text)));
                            continue;
                        }
                        uint32_t client = 0;
                        for (uint32_t i = 0; i < Read32(manager_at + 68); i++)
                            if (const uint32_t screen = Read32(Read32(manager_at + 64) + 24 * i + 8); screen && Read32(screen) == Read32(m_to_guest.at(kinds[0])))
                                client = Read32(screen + 104);
                        PPCContext& ctx = NewContext();
                        ctx.r3.u64 = manager_at;
                        uint32_t slot = 0;
                        switch (s.what)
                        {
                        case kTick: slot = 284, ctx.f1.f64 = s.seconds; break;
                        case kOpen: slot = 292, ctx.r4.u64 = m_to_guest.at(kinds[s.which]), ctx.r5.u64 = 0; break;
                        case kClose: slot = 296, ctx.r4.u64 = m_to_guest.at(kinds[s.which]), ctx.r5.u64 = s.value > 0; break;
                        default:
                            if (!client)
                                break;
                            ctx.r3.u64 = client;
                            if (s.what == kPage)
                            {
                                slot = 384, ctx.r4.u64 = give(pages[s.which]);
                            }
                            else if (s.what == kBack)
                                slot = 388;
                            else if (s.what == kClean)
                                slot = 380;
                            else if (s.what == kAsk)
                                slot = kQuestions[s.which].second, ctx.r4.s64 = s.value, ctx.r5.u64 = s.which < std::size(kQuestions) - 2 ? 0 : give(s.seconds < 0.2f ? u"collectibles" : u"gallery");
                            else if (s.what == kGame)
                            {
                                const Deed& one = kDeeds[s.which];
                                slot = one.slot, ctx.r4.s64 = one.given == kFlag ? s.value > 0 : s.value;
                                if (one.given == kFile)
                                    ctx.r4.u64 = give(kFiles[s.value]);
                            }
                            else if (const Change& one = kChanges[s.which]; one.given == 0)
                                slot = one.slot, ctx.f1.f64 = s.seconds;
                            else if (one.given == 1)
                                slot = one.slot, ctx.r4.s64 = s.value;
                            else
                                slot = one.slot, ctx.r4.s64 = s.value & 3, ctx.r5.s64 = (s.value + 1) & 3;
                        }
                        if (slot)
                            if (const uint32_t code = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), Read32(Read32(ctx.r3.u32) + slot))))
                                return code;
                    }
                    finish();
                    return 0;
                };
                const auto results = [&](const Check&, const Differ& differ) {
                    told += ours.size();
                    if (turns != their_turns)
                        differ("turns of the sounds", std::to_string(their_turns.size()), std::to_string(turns.size()));
                    if (g_asked.silent != (std::ranges::count(deeds, "silence") != 0))
                        differ("silence", std::to_string(g_asked.silent), std::to_string(!g_asked.silent));
                    std::erase(deeds, "silence"), did += deeds.size();
                    for (size_t i = 0; i < std::max(deeds.size(), their_deeds.size()); i++)
                        if (const std::string a = i < their_deeds.size() ? their_deeds[i] : "nothing", b = i < deeds.size() ? deeds[i] : "nothing"; a != b)
                        {
                            differ("what the menu does", a, b);
                            break;
                        }
                    const Native::EngineState::SavedGames& s = m_engine.saved;
                    if (GuestText(kBase) != s.branch_base || int32_t(Read32(kBranch)) != s.branch)
                        differ("where the way through the game began", Plain(GuestText(kBase)) + std::format(" {}", int32_t(Read32(kBranch))), Plain(s.branch_base) + std::format(" {}", s.branch));
                    if (GuestText(kChoice) != m_engine.menu_choice)
                        differ("the chosen file", Plain(GuestText(kChoice)), Plain(m_engine.menu_choice));
                    if (int32_t(Read32(kMade)) != m_engine.dialogs_made)
                        differ("how many windows there were", std::to_string(int32_t(Read32(kMade))), std::to_string(m_engine.dialogs_made));
                    if ((Read32(kLoaded) != 0) != m_engine.game_was_loaded || (Read32(kChosen) != 0) != m_engine.chapter_was_chosen)
                        differ("loaded, chosen", std::format("{} {}", Read32(kLoaded), Read32(kChosen)), std::format("{} {}", m_engine.game_was_loaded, m_engine.chapter_was_chosen));
                    if (const std::u16string own_setting = m_engine.setting_texts.empty() ? u"" : m_engine.setting_texts.begin()->second; their_setting != own_setting)
                        differ("the setting with the name of the file", Plain(their_setting), Plain(own_setting));
                    for (size_t i = 0; i < std::max(ours.size(), theirs.size()); i++)
                        if (const std::string a = i < theirs.size() ? theirs[i] : "nothing", b = i < ours.size() ? ours[i] : "nothing"; a != b)
                        {
                            differ("what films are told", a, b);
                            break;
                        }
                };
                m_engine.quiet_for_screens = int32_t(Read32(0x8373F870));
                std::string why, shown = "round " + std::to_string(round) + ":";
                for (const Step& s : steps)
                    shown += std::format(" {}({},{},{})", int(s.what), s.which, s.value, s.seconds);
                const int outcome = Both("menu", shown, *manager, round, why, native, original, results);
                PPC_LOOKUP_FUNC(GuestMemory::Base(), invoke) = usual, PPC_LOOKUP_FUNC(GuestMemory::Base(), sounds_turn) = usual_turn;
                PPC_LOOKUP_FUNC(GuestMemory::Base(), loading) = usual_loading, PPC_LOOKUP_FUNC(GuestMemory::Base(), command) = usual_command;
                PPC_LOOKUP_FUNC(GuestMemory::Base(), 0x829E7C48) = usual_status, m_engine.signed_in[0] = Native::EngineState::SignedIn::Here;
                m_engine.loading_films = {}, m_engine.heard.clear(), m_engine.setting_texts.clear(), m_engine.game_was_loaded = was_loaded, m_engine.chapter_was_chosen = was_chosen, m_engine.clear_up = false;
                m_engine.sounds_now = nullptr, m_engine.saved = {};
                if (m_engine.films)
                    m_engine.films->overhear = nullptr;
                good += outcome == 1, bad += outcome == 0, left += outcome < 0;
                if (outcome < 0)
                    reasons[why]++;
            }
            if (m_list)
                std::printf("menu: %zu kinds, %zu pages; %llu turned to, %llu times films were told something, %llu deeds\n", kinds.size(), pages.size() - 2, static_cast<unsigned long long>(turned), static_cast<unsigned long long>(told), static_cast<unsigned long long>(did));
            Report("menu", good, bad, left, reasons, functions, compared, untested, wrong, runs, abandoned, missing);
        }
