// Part of ParityTest (script_test.cpp): the game of a map is made and begins, and its players come into it. No map is read here, so that the
// one that is there loses its game and begins once more.

        // What the settings say of the keys of a player who has just come
        void CompareNewKeys(ScriptObject& player, const Differ& differ)
        {
            const uint32_t there = Read32(Read32(m_to_guest.at(&player) + 64) + 1120);
            ScriptObject* const here = Native::Field<ScriptObject*>(m_machine, *Native::Field<ScriptObject*>(m_machine, player, u"Actor"), u"PlayerInput");
            const std::vector<std::string> a = TextOfKeys(PlayerKeysThere(there)), b = TextOfKeys(Native::KeysOfPlayer(m_engine, *here));
            const auto list = [&](const std::vector<std::string>& of, const std::vector<std::string>& without) {
                std::vector<std::string> only;
                std::ranges::set_difference(of, without, std::back_inserter(only));
                std::string text = std::to_string(only.size()) + " of " + std::to_string(of.size()) + ": ";
                for (size_t i = 0; i < only.size() && i < 6; i++)
                    text += only[i] + "; ";
                return text;
            };
            if (a != b)
                differ("what is known of the keys", list(a, b), list(b, a));
            std::map<std::pair<size_t, ScriptName>, std::vector<ScriptName>> keys_there, keys_here;
            const uint32_t aliases = Read32(there + 396), avatars = Read32(there + 408);
            for (uint32_t i = 0; i < Read32(aliases + 64); i++)
                EachPair(Read32(aliases + 60) + 128 * i + 8, 36, [&](uint32_t e) {
                    auto& its = keys_there[{ i, NameFrom(e) }];
                    for (uint32_t n = 0; n < Read32(e + 20); n++)
                        its.push_back(NameFrom(Read32(e + 16) + 8 * n));
                });
            const auto& sets = m_engine.named_keys[Native::Field<ScriptObject*>(m_machine, *here, u"Aliases")];
            for (size_t i = 0; i < sets.size(); i++)
                for (const auto& [alias, its] : sets[i])
                    keys_here[{ i, alias }] = its;
            if (keys_there != keys_here)
                differ("the keys of names", std::to_string(keys_there.size()), std::to_string(keys_here.size()));
            std::map<ScriptName, std::u16string> pictures;
            EachPair(avatars + 60, 28, [&](uint32_t e) { pictures[NameFrom(e)] = TextAt(e + 8); });
            const auto& own = m_engine.key_pictures[Native::Field<ScriptObject*>(m_machine, *here, u"Avatars")];
            if (!std::ranges::equal(pictures, own))
                differ("the pictures of keys", std::to_string(pictures.size()), std::to_string(own.size()));
        }

        uint32_t m_asked_for_settings = 0;
        void RunWorldBegins(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            constexpr uint32_t kRead = 0x8275CF48, kSetGame = 0x82765658, kBegin = 0x82765A18, kBring = 0x8269CEE0, kGoes = 0x82B66878, kSize = 68, kUrl = 220;
            constexpr const char16_t* kAddresses[] = { u"SHSuper?chapter=BUS_Main", u"SHMenu", u"SHSuper?load?chapter=MON_Main", u"SHEntry?name=x#gate", u"SHSuper" };
            ScriptObject* const info = Native::Steps::WorldInfo(m_engine);
            if (!info || !m_engine.engine)
                return;
            using Kept = std::tuple<ScriptObject*, ScriptObject*, ScriptObject*, ScriptObject*, ScriptObject*, ScriptObject*, ScriptObject*, ScriptObject*>;
            const auto keepers = [&] { return std::tie(m_engine.foot_steps, m_engine.pickups, m_engine.blows, m_engine.impacts, m_engine.noises, m_engine.entities, m_engine.touched, m_engine.thoughts); };
            const Kept before = keepers();
            const auto keys_before = m_engine.player_keys;
            const auto named_before = m_engine.named_keys;
            const auto pictures_before = m_engine.key_pictures;
            constexpr uint32_t kKeepers[] = { 0x837ABEE8, 0x837ABF50, 0x837AB52C, 0x837AB7E0, 0x837AC114, 0x837AB7B4, 0x837AB5D4 };
            constexpr const char* kTitles[] = { "the game of a map", "a world that begins", "a player who comes into a map", "a game that goes" };
            for (uint32_t part = 0; part < std::size(kTitles); part++)
            {
                const char* const kTitle = kTitles[part];
                uint32_t good = 0, bad = 0, left = 0;
                std::map<std::string, uint32_t> reasons;
                for (uint32_t round = g_from; round < g_from + m_rounds; round++)
                {
                    m_shown = bad >= 3 ? m_show : 0, g_running = kTitle, g_arena = kArena;
                    m_random.seed(round);
                    const std::u16string text = kAddresses[round % std::size(kAddresses)];
                    const Native::MapAddress address = Native::ReadAddress(nullptr, text), old = GuestAddress(Read32(kWorld) + kUrl);
                    const bool anew = Pick(2) != 0; // nobody keeps lists yet
                    const bool no_volume = part == 1 && Pick(2) != 0; // the volume of all places that are in no other is made when somebody asks for it
                    ScriptObject* const player = m_machine.Use(*reinterpret_cast<ScriptObject* const*>(Native::Field<Native::ScriptArray>(m_machine, *m_engine.engine, u"GamePlayers").data));
                    // Whether the console keeps settings for the player, whom the game sees in any case
                    g_console_answers = Pick(2) != 0, g_nobody_there = !g_console_answers && part == 2;
                    const Native::EngineState::SignedIn here = m_engine.signed_in[0];
                    m_machine.Register(u"OnlineSubsystemLive.OnlineSubsystemLive.GetLoginStatus", [here](Native::NativeCall& call) { call.Return(uint8_t(call.Get<uint8_t>(0) == 0 ? here : Native::EngineState::SignedIn::Nobody)); });
                    std::vector<std::u16string> asked;
                    g_packages_asked.clear();
                    m_engine.has_package = [](const std::u16string& name) { return name != u"NotesRecords"; };
                    m_engine.load_package = [&](const std::u16string& name, const std::function<void(ScriptObject*)>&) { asked.push_back(name); };
                    const auto native = [&] {
                        m_engine.address = old;
                        m_engine.signed_in[0] = g_console_answers ? here : Native::EngineState::SignedIn::Nobody;
                        if (part == 2)
                            return Native::BringPlayer(m_machine, m_engine, *player, address), m_machine.ClearWarnings();
                        if (part == 3)
                            return Native::GameGoes(m_machine, m_engine, *m_machine.Use(Native::Field<ScriptObject*>(m_machine, *info, u"Game"))), m_machine.ClearWarnings();
                        Native::Field<ScriptObject*>(m_machine, *info, u"Game") = nullptr;
                        if (anew)
                            m_engine.foot_steps = m_engine.pickups = m_engine.blows = m_engine.impacts = m_engine.noises = m_engine.entities = m_engine.touched = nullptr;
                        Native::Field<bool>(m_machine, *info, u"bBegunPlay") = false, m_engine.before_play = true;
                        if (no_volume)
                            Native::Field<ScriptObject*>(m_machine, *info, u"PhysicsVolume") = nullptr;
                        Native::SetGame(m_machine, m_engine, address);
                        if (part == 0)
                            return m_machine.ClearWarnings();
                        Native::BeginWorld(m_machine, m_engine, address);
                        m_machine.ClearWarnings(); // the original's are for its makers
                        // The programs here know every class. In the memory file only what was loaded then is there, and the package that a map asks for does not come.
                        const Native::DefinitionId nobody = m_program.Find(u"SHGameContent.SHPawnCharlesEmpty");
                        ScriptObject* const game = m_machine.Use(Native::Field<ScriptObject*>(m_machine, *info, u"Game"));
                        if (ScriptObject*& person = Native::Field<ScriptObject*>(m_machine, *game, u"DefaultPawnClass"); person && person->stored == nobody && !m_to_guest.contains(person))
                            person = nullptr;
                    };
                    const auto original = [&]() -> uint32_t {
                        const uint32_t url = Allocate(kSize), error = Allocate(12), letters = Allocate(uint32_t(2 * text.size()) + 2), own = m_to_guest.at(info);
                        for (uint32_t k = 0; k < text.size(); k++)
                            GuestMemory::Write16(letters + 2 * k, uint16_t(text[k]));
                        const auto call = [&](uint32_t function, uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
                            PPCContext& ctx = NewContext();
                            ctx.r3.u64 = a, ctx.r4.u64 = b, ctx.r5.u64 = c, ctx.r6.u64 = d;
                            return RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), function));
                        };
                        if (const uint32_t code = call(kRead, url, 0, letters, 0))
                            return code;
                        if (part == 2)
                        {
                            const uint32_t words = Allocate(12);
                            Write32(words, letters), Write32(words + 4, uint32_t(text.size()) + 1), Write32(words + 8, uint32_t(text.size()) + 1);
                            const uint32_t code = call(kBring, m_to_guest.at(player), words, error, 0), online = m_to_guest.at(m_world.Find(u"Transient.OnlineSubsystemLive_0"));
                            m_asked_for_settings = Read32(online + 808), Write32(online + 808, 0); // what is under way has no form of its own in scripts
                            g_warnings = 0;
                            return code;
                        }
                        if (part == 3)
                        {
                            const uint32_t game = Read32(own + 1044), kept[] = { Read32(game + 28), Read32(game + 32), Read32(game + 36) };
                            const uint32_t code = call(kGoes, game, 0, 0, 0);
                            for (uint32_t k = 0; k < std::size(kept); k++) // 8236A000: no package looks after the object any more, and that is noted
                                Write32(game + 28 + 4 * k, kept[k]);
                            Write32(game + 12, Read32(game + 12) & ~0x20000u), g_warnings = 0;
                            return code;
                        }
                        Write32(own + 1044, 0), Write32(own + 684, Read32(own + 684) & ~0x00800000u);
                        if (no_volume)
                            Write32(own + 316, 0);
                        if (anew)
                            for (const uint32_t at : kKeepers)
                                Write32(at, 0);
                        uint32_t code = call(kSetGame, url, 0, 0, 0);
                        if (!code && part == 1)
                            code = call(kBegin, url, 1, 0, 0);
                        g_warnings = 0;
                        return code;
                    };
                    std::string why;
                    const int outcome = Both(kTitle, "round " + std::to_string(round) + ", " + Plain(text) + (anew ? ", anew" : ""), *info, round, why, native, original, [&](const Check&, const Differ& differ) {
                        if (!(GuestAddress(Read32(kWorld) + kUrl) == m_engine.address))
                            differ("the world's address", Plain(Native::AddressText(GuestAddress(Read32(kWorld) + kUrl))), Plain(Native::AddressText(m_engine.address)));
                        if (asked != g_packages_asked)
                            differ("the packages that are to come", g_packages_asked.empty() ? "" : Plain(g_packages_asked[0]), asked.empty() ? "" : Plain(asked[0]));
                        if (part == 2 && m_asked_for_settings != m_engine.settings_to_read.size())
                            differ("settings that are to come", std::to_string(m_asked_for_settings), std::to_string(m_engine.settings_to_read.size()));
                        if (part == 2)
                            CompareNewKeys(*player, differ);
                        if (part == 3)
                        {
                            const ScriptObject* const here[] = { m_engine.foot_steps, m_engine.pickups, m_engine.blows, m_engine.impacts, m_engine.noises, m_engine.entities, m_engine.touched };
                            for (size_t k = 0; k < std::size(here); k++)
                                if (ObjectFrom(kKeepers[k]) != here[k])
                                    differ("who keeps list " + std::to_string(k), std::to_string(Read32(kKeepers[k])), here[k] ? "one" : "nobody");
                        }
                    });
                    m_engine.player_keys = keys_before, m_engine.named_keys = named_before, m_engine.key_pictures = pictures_before;
                    m_engine.settings_to_read.clear(), m_engine.signed_in[0] = here, g_console_answers = g_nobody_there = false;
                    keepers() = before, m_engine.address = {}, m_engine.before_play = false, m_engine.has_package = nullptr, m_engine.load_package = nullptr, m_engine.setting_texts.clear();
                    good += outcome == 1, bad += outcome == 0, left += outcome < 0;
                    if (outcome < 0)
                        reasons[why]++;
                }
                Report(kTitle, good, bad, left, reasons, functions, compared, untested, wrong, runs, abandoned, missing);
            }
        }
