// Part of ParityTest (script_test.cpp): parts of a level that leave the world and come back, as the engine's 827640A8 decides it from what a script has asked for.

        // What the original has loaded for the parts of the world, but does not show
        std::vector<Native::Level> HiddenLevels(ScriptObject& info)
        {
            const uint32_t world = Read32(kWorld), list = m_to_guest.at(&info) + Guest(Native::VariableOf(m_machine, *info.type, u"StreamingLevels")).offset;
            std::vector<Native::Level> hidden;
            for (uint32_t i = 0; i < Read32(list + 4); i++)
            {
                const uint32_t part = Read32(Read32(list) + 4 * i), level = part ? Read32(part + 68) : 0;
                bool there = !level;
                for (uint32_t k = 0; k < Read32(world + 72); k++)
                    there = there || Read32(Read32(world + 68) + 4 * k) == level;
                if (!there)
                    hidden.push_back(LevelFrom(part + 68));
            }
            return hidden;
        }

        static constexpr uint32_t kPresent = 0x837CE530, kReturned = 0x837CE508, kNamed = 0x83790144; // -31875:-6864, -6904, -31879:324
        // What the saved game knows of the levels, as it is in the snapshot
        static inline std::map<std::u16string, std::vector<uint8_t>> m_parts_there; // the files that the console was left with, which nobody here has: with nothing in them
        Native::EngineState::SavedGames SavedGamesThere()
        {
            Native::EngineState::SavedGames known;
            for (uint32_t i = 0; i < Read32(kPresent + 4); i++)
                known.present.push_back(NameFrom(Read32(kPresent) + 8 * i));
            for (uint32_t i = 0; i < Read32(kReturned + 4); i++)
                known.returned.push_back({ NameFrom(Read32(kReturned) + 12 * i), int32_t(Read32(Read32(kReturned) + 12 * i + 8)) });
            known.named = Read32(kNamed), known.changes_map = Read32(0x83790188) != 0;
            known.now = [] { return Native::EngineState::SavedGames::Time{ int32_t(g_clock[0]), int32_t(g_clock[1]), int32_t(g_clock[2]), int32_t(g_clock[3]), int32_t(g_clock[4]), int32_t(g_clock[5]), int32_t(g_clock[6]), int32_t(g_clock[7]) }; };
            known.owner = [] { return std::u16string(u"00095EED00000001"); };
            m_parts_there.clear();
            ScriptObject* const manager = Native::SaveManager(m_machine, m_engine);
            if (ScriptObject* const list = manager ? m_machine.Use(Native::Field<ScriptObject*>(m_machine, *manager, u"Templist")) : nullptr)
            {
                const ScriptArray& kept = Native::Field<ScriptArray>(m_machine, *list, u"List");
                for (int32_t i = 0; i < kept.count; i++)
                {
                    const Native::Members entry = Native::InList(m_machine, *list, u"List", kept, i);
                    std::vector<std::byte> bytes(16);
                    if (entry.Get<int32_t>(u"save_type") == 1)
                        bytes[7] = std::byte(8); // no things, and where their list is
                    std::vector<uint8_t>& file = m_parts_there[entry.Get<std::u16string>(u"ShortPath")];
                    file.assign(16, 0), file[7] = uint8_t(bytes[7]);
                    known.parts.push_back({ entry.Get<int32_t>(u"save_type"), entry.Get<std::u16string>(u"Path"), std::move(bytes) });
                }
            }
            return known;
        }
        // The original finds these files, and those that it writes meanwhile
        void FilesForOriginal()
        {
            g_written.clear();
            Write32(0x837CE53C + 4, 0); // -31875:-6852
            static uint32_t s_opened;
            s_opened = FileToRead({});
            const uint32_t files = ReaderForOriginal();
            PPC_LOOKUP_FUNC(GuestMemory::Base(), 0x8302FF44) = [](PPCContext& ctx, uint8_t*) { // 24: opens a file
                const std::u16string name = TextAt(ctx.r4.u32);
                const auto it = std::find_if(g_written.rbegin(), g_written.rend(), [&](const Written& w) { return w.path == name; });
                s_file = it != g_written.rend() ? it->bytes : m_parts_there[name], s_place = 0;
                ctx.r3.u64 = s_opened;
            };
            Write32(Read32(files) + 24, 0x8302FF44), Write32(0x83790190, files);
        }
        // Files are written after the frame that asks for it, and then the original is told
        uint32_t TellOfFiles(size_t& told)
        {
            const uint32_t messages = g_warnings;
            for (; told < g_written.size(); told++)
            {
                PPCContext& done = NewContext();
                done.r3.u64 = g_written[told].callback, done.r4.u64 = Allocate(64);
                if (const uint32_t code = RunOriginal(done, PPC_LOOKUP_FUNC(GuestMemory::Base(), 0x82C75100)))
                    return code;
            }
            g_warnings = messages;
            return 0;
        }

        void RunStreaming(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            constexpr uint32_t kToUnload = 0x837C5D5C, kPerTick = 0x83798748; // -31876:23900, -31878:-30904
            ScriptObject* const info = Native::Steps::WorldInfo(m_engine);
            std::vector<ScriptObject*> parts;
            const ScriptArray& all = Native::Field<ScriptArray>(m_machine, *info, u"StreamingLevels");
            for (int32_t i = 0; i < all.count; i++)
                if (ScriptObject* const part = m_machine.Use(reinterpret_cast<ScriptObject**>(all.data)[i]);
                    part && m_program.IsA(part->type->id, m_program.Find(u"Engine.LevelStreamingKismet")) && Native::Field<ScriptObject*>(m_machine, *part, u"LoadedLevel"))
                    parts.push_back(part);
            if (parts.empty())
                return;
            const double per_tick = std::bit_cast<double>(uint64_t(Read32(kPerTick)) << 32 | Read32(kPerTick + 4));
            const uint32_t unclean = Read32(Read32(kWorld) + 400);
            const std::vector<Native::Level> hidden = HiddenLevels(*info);
            const Native::EngineState::SavedGames known = SavedGamesThere();
            enum What { kHides, kReturns, kSlowly, kUnloads, kWhats };
            constexpr const char* kTitles[] = { "streaming: hides", "streaming: returns", "streaming: returns slowly", "streaming: unloads" };
            for (int what = 0; what < kWhats; what++)
            {
                const char* const title = kTitles[what];
                uint32_t good = 0, bad = 0, left = 0;
                std::map<std::string, uint32_t> reasons;
                for (uint32_t round = g_from; round < g_from + m_rounds; round++)
                {
                    m_shown = bad >= 3 ? m_show : 0, g_running = title, g_arena = kArena;
                    m_random.seed(round);
                    m_engine.memories = Memories();
                    ScriptObject& part = *parts[round % parts.size()];
                    // Tenths of a millisecond and one tick, so that nothing ends at exactly the 5 milliseconds that a level has: the last bit of a time
                    // would decide then, and the original rounds once where the seconds here were rounded before.
                    const uint64_t step = what == kSlowly ? uint64_t(5 + Pick(60)) * 5000 + 1 : 0, from = uint64_t(1) << 40;
                    const uint32_t frames = what == kHides || what == kUnloads ? 1 : what == kReturns ? 2 : 2 + Pick(200);
                    // What a script asks for before each frame
                    const auto asks = [&](uint32_t frame) { return std::pair(what != kUnloads, frame != 0); };
                    const auto native = [&] {
                        m_engine.hidden_levels = hidden, m_engine.unclean = std::bit_cast<float>(unclean), m_engine.level_requests = 0, m_engine.loads = [] { return false; };
                        m_engine.saved = known;
                        ScriptObject* const game = Native::GameOf(m_machine, m_engine);
                        m_engine.map_contents = MapContentsFrom(game ? Native::Field<ScriptObject*>(m_machine, *game, u"MapWorker") : nullptr);
                        uint64_t ticks = from;
                        m_engine.clock = [&] { return double(ticks += step) * per_tick; };
                        for (uint32_t i = 0; i < frames; i++)
                        {
                            std::tie(Native::Field<bool>(m_machine, part, u"bShouldBeLoaded"), Native::Field<bool>(m_machine, part, u"bShouldBeVisible")) = asks(i);
                            Native::UpdateStreaming(m_machine, m_engine);
                        }
                    };
                    const auto original = [&]() -> uint32_t {
                        g_ticks = from, g_tick_step = step;
                        const struct Ended { ~Ended() { g_ticks.reset(), g_tick_step = 0; } } ended;
                        FilesForOriginal();
                        size_t told = 0;
                        for (uint32_t i = 0; i < frames; i++)
                        {
                            const auto [loaded, visible] = asks(i);
                            const uint32_t flags = m_to_guest.at(&part) + 96;
                            Write32(flags, (Read32(flags) & ~0x00C00000u) | (loaded ? 0x00800000u : 0) | (visible ? 0x00400000u : 0));
                            PPCContext& ctx = NewContext();
                            ctx.r3.u64 = Read32(kWorld), ctx.r4.u64 = 0;
                            if (const uint32_t code = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), 0x827640A8)))
                                return code;
                            if (const uint32_t code = TellOfFiles(told))
                                return code;
                        }
                        return 0;
                    };
                    std::string why;
                    const std::string shown = "round " + std::to_string(round) + ", " + Plain(m_world.Names().Text(Native::Field<ScriptName>(m_machine, part, u"PackageName"))) + ", " + std::to_string(frames) + " frames";
                    const int outcome = Both(title, shown, part, round, why, native, original, [&](const Check&, const Differ& differ) {
                        const auto same = [&](const std::string& of, uint32_t theirs, uint32_t ours) {
                            if (theirs != ours)
                                differ(of, std::to_string(theirs), std::to_string(ours));
                        };
                        const uint32_t world = Read32(kWorld);
                        const auto same_levels = [&](const char* of, const std::vector<Native::Level>& theirs, const std::vector<Native::Level>& ours) {
                            same(of, uint32_t(theirs.size()), uint32_t(ours.size()));
                            for (const Native::Level& a : theirs)
                            {
                                const auto it = std::ranges::find_if(ours, [&](const Native::Level& l) { return l.object == a.object; });
                                const std::string name = std::string(of) + ", " + Plain(a.object->path);
                                if (it == ours.end())
                                {
                                    differ(name, "there", "not there");
                                    continue;
                                }
                                same(name + ": actors", a.actors == it->actors, true), same(name + ": those with a turn", a.with_tick == it->with_tick, true), same(name + ": the first that moves", uint32_t(a.first_dynamic), uint32_t(it->first_dynamic));
                                const Native::Level::Arrival &x = a.arrival, &y = it->arrival;
                                const auto flags = [](const Native::Level::Arrival& v) { return std::format("{}{}{}{}{}{}{}{}{} {} {}", v.placed, v.parts, v.walls, v.bodies, v.started, v.begun, v.connected, v.graphs, v.sorted, v.next_part, v.next_body); };
                                if (flags(x) != flags(y))
                                    differ(name + ": how far it is", flags(x), flags(y));
                                same(name + ": leaves", a.leaving, it->leaving);
                            }
                        };
                        same_levels("levels", LevelsFrom(), m_engine.levels), same_levels("hidden levels", HiddenLevels(*info), m_engine.hidden_levels);
                        same("which one enters", ObjectFrom(world + 92) == m_engine.arriving.level, true), same("levels to give back", Read32(kToUnload + 4), uint32_t(m_engine.levels_to_unload.size()));
                        same("levels that are there", Read32(kPresent + 4), uint32_t(m_engine.saved.present.size())), same("levels that have come back", Read32(kReturned + 4), uint32_t(m_engine.saved.returned.size()));
                        same("names made", Read32(kNamed), m_engine.saved.named);
                        same("since it was cleaned", Read32(world + 400), std::bit_cast<uint32_t>(m_engine.unclean));
                    });
                    m_engine.hidden_levels.clear(), m_engine.arriving = {}, m_engine.levels_to_show.clear(), m_engine.levels_to_unload.clear(), m_engine.clock = {}, m_engine.loads = {}, m_engine.unclean = 0, m_engine.saved = {};
                    m_engine.levels = m_levels;
                    good += outcome == 1, bad += outcome == 0, left += outcome < 0;
                    if (outcome < 0)
                        reasons[why]++;
                }
                Report(title, good, bad, left, reasons, functions, compared, untested, wrong, runs, abandoned, missing);
            }
        }
