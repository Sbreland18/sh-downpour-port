// Part of ParityTest (script_test.cpp): a map that takes the place of another, natively and by the original.

        // Addresses made of pieces that mean something in them, and of others
        std::u16string MadeAddress(uint32_t most)
        {
            static const std::u16string kPieces[] = { u"SHMenu", u"SHSuper", u"?", u"#", u"/", u"//", u":", u".", u"=", u"?chapter=", u"BUS", u"?listen", u"?Name=Murphy", u"?name", u"?Team=1", u"?CLASS=a.b",
                u"?load", u"?QUIET", u"?Peer", u"unreal:", u"UNREAL://", u"http://", u"C:\\maps\\one", u"192.168.0.1", u":80", u":-7", u"x.umap", u"x.usa", u".DEMO", u".umapx", u".usa/", u" ", u"ab", u"7777", u"%", u"", u"?a?b", u"?a=1",
                u"SHEntry", u"?failed", u"?closed", u"/portal", u"a/b/c", u"?Skin=", u"?Face=2", u"?Voice", u"?OverrideClass=q", u"?chapter=BUS_Main", u"#one" };
            std::u16string text;
            for (uint32_t left = 1 + Pick(most); left > 0; left--)
                text += kPieces[Pick(uint32_t(std::size(kPieces)))];
            return text;
        }

        Native::MapAddress GuestAddress(uint32_t at)
        {
            Native::MapAddress a;
            a.protocol = GuestText(at), a.host = GuestText(at + 12), a.port = int32_t(Read32(at + 24)), a.map = GuestText(at + 28), a.portal = GuestText(at + 52), a.valid = Read32(at + 64) != 0;
            for (uint32_t i = 0; i < Read32(at + 44); i++)
                a.options.push_back(GuestText(Read32(at + 40) + 12 * i));
            return a;
        }

        void RunAddresses(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            constexpr uint32_t kRead = 0x8275CF48, kWrite = 0x8275DC58, kOption = 0x8275E410, kAdd = 0x8275DFA8, kSize = 68;
            uint32_t good = 0, bad = 0, left = 0;
            std::map<std::string, uint32_t> reasons;
            constexpr const char* kTitle = "the address of a map";
            const auto letters = [&](const std::u16string& s) {
                const uint32_t at = Allocate(uint32_t(2 * s.size()) + 2);
                for (uint32_t k = 0; k <= s.size(); k++)
                    GuestMemory::Write16(at + 2 * k, k < s.size() ? uint16_t(s[k]) : uint16_t(0));
                return at;
            };
            const auto there = [&](uint32_t at) { return GuestAddress(at); };
            for (uint32_t round = g_from; round < g_from + m_rounds * 200; round++)
            {
                g_running = kTitle, g_arena = kArena;
                m_random.seed(round);
                const std::u16string first = MadeAddress(5), second = MadeAddress(8), added = MadeAddress(2), name = MadeAddress(1);
                const uint32_t how = Pick(3);
                const bool whole = Pick(2) != 0, alone = how == 0 && Pick(2) != 0;
                Native::MapAddress before = Native::ReadAddress(nullptr, first), after = Native::ReadAddress(alone ? nullptr : &before, second, Native::Travel(how)), more = after;
                Native::AddOption(more, added);
                const std::u16string text = Native::AddressText(after, whole), option = Native::OptionOf(more, name).value_or(u"none");

                Native::MapAddress their_before, their_after, their_more;
                std::u16string their_text, their_option;
                g_watching = true;
                uint32_t failed = 0;
                const auto call = [&](uint32_t function, uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
                    PPCContext& ctx = NewContext();
                    ctx.r3.u64 = a, ctx.r4.u64 = b, ctx.r5.u64 = c, ctx.r6.u64 = d;
                    failed = failed ? failed : RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), function));
                    return ctx.r3.u32;
                };
                const uint32_t one = Allocate(kSize), two = Allocate(kSize), written = Allocate(12);
                call(kRead, one, 0, letters(first), 0), their_before = there(one);
                call(kRead, two, alone ? 0 : one, letters(second), how), their_after = there(two);
                call(kWrite, written, two, whole, 0), their_text = GuestText(written);
                call(kAdd, two, letters(added), 0, 0), their_more = there(two);
                for (uint32_t at = call(kOption, two, letters(name), letters(u"none"), 0); !failed && GuestMemory::Read16(at); at += 2)
                    their_option += char16_t(GuestMemory::Read16(at));
                g_watching = false;
                PutBack();
                runs++;
                std::string differ = failed ? "the original fails" : !(before == their_before) ? "the one before" : !(after == their_after) ? "the address" : text != their_text ? "its text" : !(more == their_more) ? "one more option"
                    : option != their_option ? "an option" : "";
                if (differ.empty())
                {
                    good++;
                    continue;
                }
                if (bad++ < m_show)
                    std::printf("  DIFFERENT in round %u, %s: \"%s\" then \"%s\" (%u), with \"%s\", \"%s\"\n    native \"%s\" %d \"%s\", original \"%s\" %d \"%s\"\n", round, differ.c_str(), Plain(first).c_str(), Plain(second).c_str(), how,
                        Plain(added).c_str(), Plain(name).c_str(), Plain(text).c_str(), int(after.valid), Plain(option).c_str(), Plain(their_text).c_str(), int(their_after.valid), Plain(their_option).c_str());
            }
            Report(kTitle, good, bad, left, reasons, functions, compared, untested, wrong, runs, abandoned, missing);
        }

        // The old world ends, and there is no next one: 825C2EB8 where no package can be loaded
        void RunWorldEnds(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            constexpr uint32_t kLoadMap = 0x825C2EB8, kRead = 0x8275CF48, kSize = 68;
            constexpr uint32_t kNext = 0x837CDDE4, kChanges = 0x83790188, kSign = 0x83790150, kPresent = 0x837CE530; // -31875:-8732, -31879:392, 336, -31875:-6864
            constexpr const char* kTitle = "a world that ends";
            ScriptObject* const info = Native::Steps::WorldInfo(m_engine);
            if (!info || !m_engine.engine)
                return;
            const std::vector<Native::Level> hidden = HiddenLevels(*info);
            uint32_t good = 0, bad = 0, left = 0;
            std::map<std::string, uint32_t> reasons;
            constexpr const char16_t* kAddresses[] = { u"SHSuper?chapter=BUS_Main", u"SHMenu", u"SHSuper?quiet", u"SHEntry?Game=SHGame.SHGameInfo?name=x", u"SHSuper" };
            const auto rest = [&] { return std::tie(m_engine.lines, m_engine.brief_lines, m_engine.current, m_engine.subsystems, m_engine.solid, m_engine.bodies, m_engine.solid_scene); };
            const std::tuple before = std::make_tuple(m_engine.lines, m_engine.brief_lines, m_engine.current, m_engine.subsystems, m_engine.solid, m_engine.bodies, m_engine.solid_scene);
            for (uint32_t round = g_from; round < g_from + m_rounds; round++)
            {
                m_shown = bad >= 3 ? m_show : 0, g_running = kTitle, g_arena = kArena;
                m_random.seed(round);
                m_engine.memories = Memories();
                const std::u16string text = kAddresses[round % std::size(kAddresses)];
                const Native::MapAddress address = Native::ReadAddress(nullptr, text);
                const std::u16string next = Pick(2) ? address.map : std::u16string();
                const bool sign = Pick(3) == 0;
                LoadingFilms own;
                own.knows_all = Pick(2) != 0;
                g_films = own, g_no_films = true;
                m_engine.loading_films.show = [&own](const std::u16string& film) { return own.Show(film); };
                const auto native = [&] {
                    m_engine.hidden_levels = hidden, m_engine.level_requests = 0, m_engine.loads = [] { return false; };
                    m_engine.saved = {}, m_engine.saved.changes_map = Read32(kChanges) != 0, m_engine.saved.sign_is_there = sign, m_engine.saved.next_map = next;
                    for (uint32_t i = 0; i < Read32(kPresent + 4); i++)
                        m_engine.saved.present.push_back(NameFrom(Read32(kPresent) + 8 * i));
                    Native::EndWorld(m_machine, m_engine, address);
                };
                const auto original = [&]() -> uint32_t {
                    const uint32_t url = Allocate(kSize), error = Allocate(12), letters = Allocate(uint32_t(2 * text.size()) + 2);
                    for (uint32_t k = 0; k < text.size(); k++)
                        GuestMemory::Write16(letters + 2 * k, uint16_t(text[k]));
                    PPCContext& reads = NewContext();
                    reads.r3.u64 = url, reads.r4.u64 = 0, reads.r5.u64 = letters, reads.r6.u64 = 0;
                    if (const uint32_t code = RunOriginal(reads, PPC_LOOKUP_FUNC(GuestMemory::Base(), kRead)))
                        return code;
                    const uint32_t name = Allocate(uint32_t(2 * next.size()) + 2);
                    for (uint32_t k = 0; k < next.size(); k++)
                        GuestMemory::Write16(name + 2 * k, uint16_t(next[k]));
                    Write32(kNext, next.empty() ? 0 : name), Write32(kNext + 4, next.empty() ? 0 : uint32_t(next.size()) + 1), Write32(kNext + 8, Read32(kNext + 4)), Write32(kSign, sign);
                    Write32(0x83790190, ReaderForOriginal()); // -31879:400
                    g_only_ends = true;
                    const struct Ended { ~Ended() { g_only_ends = false; } } ended;
                    PPCContext& ctx = NewContext();
                    ctx.r3.u64 = m_to_guest.at(m_engine.engine), ctx.r4.u64 = url, ctx.r5.u64 = 0, ctx.r6.u64 = error;
                    return RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), kLoadMap));
                };
                std::string why;
                const int outcome = Both(kTitle, "round " + std::to_string(round) + ", " + Plain(text), *info, round, why, native, original, [&](const Check&, const Differ& differ) {
                    if (g_films != own)
                        differ("films over the whole screen", std::to_string(g_films.shown.size()), std::to_string(own.shown.size()));
                    if (Read32(kPresent + 4) != m_engine.saved.present.size())
                        differ("levels that are there", std::to_string(Read32(kPresent + 4)), std::to_string(m_engine.saved.present.size()));
                });
                g_no_films = false, m_engine.loading_films = {};
                m_engine.hidden_levels.clear(), m_engine.arriving = {}, m_engine.levels_to_show.clear(), m_engine.levels_to_unload.clear(), m_engine.loads = {}, m_engine.saved = {};
                m_engine.levels = m_levels, m_engine.scene = Read32(Read32(kWorld) + 64), m_engine.world = ObjectFrom(kWorld), rest() = before;
                good += outcome == 1, bad += outcome == 0, left += outcome < 0;
                if (outcome < 0)
                    reasons[why]++;
            }
            Report(kTitle, good, bad, left, reasons, functions, compared, untested, wrong, runs, abandoned, missing);
        }
