        // Part of the class in script_test.cpp: the advice in the film that is shown while something is loaded.
        void RunLoadingHints(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            const uint32_t films = Read32(0x837AAE74), translator = films ? Read32(films + 188) : 0; // -31877:-20876
            if (!translator || !m_engine.engine)
                return;
            constexpr const char16_t* kChapters[] = { u"", u"common", u"00_pe_diner", u"00_pe_prison", u"00_pe_devils_pit", u"00_pe_monastery", u"00_pe_radiostation", u"t00_pe_town", u"01_mon_entrance_ai2", u"nowhere" };
            constexpr const char16_t* kKillers[] = { u"", u"shpawnscreamer", u"shpawnminer", u"shpawnshadow", u"shpawnshade", u"shpawnjuggernaut", u"shpawnwheelman", u"shpawnbrawler", u"SHPawnBogeyman", u"somebody" };
            uint32_t good = 0, bad = 0, left = 0;
            std::map<std::string, uint32_t> reasons;
            std::set<std::u16string> said;
            uint64_t special = 0, rare = 0;
            for (uint32_t round = 0; round < m_rounds; round++)
            {
                m_shown = bad ? m_show : 0, g_running = "loading-hints", g_arena = kArena;
                m_random.seed(round);
                const std::u16string chapter = kChapters[Pick(uint32_t(std::size(kChapters)))], killer = kKillers[Pick(uint32_t(std::size(kKillers)))];
                const bool own = !Pick(6), saves = Pick(2) != 0; // `own`: whoever killed the player in this saved state
                const float save_shows = Pick(2) ? 0.5f : 0.0f;
                std::u16string ours, our_word, our_killer, theirs, their_word, their_killer;
                const auto native = [&] {
                    our_killer = own ? Native::Killer(m_machine, m_engine) : killer;
                    const Native::LoadingHints hints = Native::HintsFor(m_machine, m_engine, chapter, our_killer);
                    special += !hints.special.empty(), rare += !hints.rare.empty();
                    ours = hints.Choose([&] { return m_machine.random.Next(); });
                    if (ScriptObject* const manager = Native::SaveManager(m_machine, m_engine))
                        Native::Field<bool>(m_machine, *manager, u"SaveInProgress") = saves;
                    m_engine.turn.save_shows = save_shows;
                    our_word = Native::LoadingWord(m_machine, m_engine);
                };
                const auto original = [&]() -> uint32_t {
                    g_arena = kArena, g_watching = true;
                    const auto text = [](const std::u16string& what) {
                        const uint32_t at = Allocate(12), letters = Allocate(uint32_t(what.size() + 1) * 2);
                        for (size_t i = 0; i <= what.size(); i++)
                            GuestMemory::Write16(letters + uint32_t(i) * 2, i < what.size() ? uint16_t(what[i]) : uint16_t(0));
                        Write32(at, what.empty() ? 0 : letters), Write32(at + 4, what.empty() ? 0 : uint32_t(what.size()) + 1), Write32(at + 8, what.empty() ? 0 : uint32_t(what.size()) + 1);
                        return at;
                    };
                    g_killer = own ? std::nullopt : std::optional(killer);
                    const struct Done { ~Done() { g_killer.reset(); } } done;
                    uint32_t code = 0;
                    const auto run = [&](uint32_t function, uint32_t r4, uint32_t r5) {
                        const uint32_t out = text({});
                        PPCContext& ctx = NewContext();
                        ctx.r3.u64 = out, ctx.r4.u64 = r4, ctx.r5.u64 = r5;
                        code = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), function));
                        return code ? std::u16string() : GuestText(out);
                    };
                    theirs = run(0x82B639E8, translator, text(chapter)); // as 82A3BA78 does it
                    if (!code && theirs.empty())
                        theirs = run(0x82A3BE80, text(chapter), translator);
                    if (!code && theirs.empty())
                        theirs = run(0x82A3BE80, text(u"common"), translator);
                    if (!code)
                    {
                        const uint32_t out = text({});
                        PPCContext& ctx = NewContext();
                        ctx.r3.u64 = out;
                        code = own ? RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), 0x82B63DB8)) : 0;
                        their_killer = own ? GuestText(out) : killer;
                    }
                    if (ScriptObject* const manager = Native::SaveManager(m_machine, m_engine); manager && m_to_guest.contains(manager))
                        Write32(m_to_guest.at(manager) + 104, (Read32(m_to_guest.at(manager) + 104) & ~0x10000000u) | (saves ? 0x10000000u : 0));
                    Write32(0x837AB7CC, std::bit_cast<uint32_t>(save_shows));
                    if (!code)
                        their_word = run(0x82B638C0, translator, Read32(text(u"%loading_text%")));
                    return code;
                };
                std::string why;
                const int outcome = Both("loading-hints", "round " + std::to_string(round) + ", " + Plain(chapter) + ", " + (own ? "its own" : Plain(killer)), *m_engine.engine, round, why, native, original, [&](const Check&, const Differ& differ) {
                    if (ours != theirs)
                        differ("the advice", Plain(theirs), Plain(ours));
                    if (our_killer != their_killer)
                        differ("who kills the player", Plain(their_killer), Plain(our_killer));
                    if (our_word != their_word)
                        differ("what the player waits for", Plain(their_word), Plain(our_word));
                    said.insert(ours);
                });
                m_engine.turn.save_shows = 0.0f;
                good += outcome == 1, bad += outcome == 0, left += outcome < 0;
                if (outcome < 0)
                    reasons[why]++;
            }
            if (m_list)
                std::printf("loading-hints: %zu different ones; %llu times there was one about who kills the player, %llu times a rare one\n", said.size(), static_cast<unsigned long long>(special), static_cast<unsigned long long>(rare));
            Report("loading-hints", good, bad, left, reasons, functions, compared, untested, wrong, runs, abandoned, missing);
        }
