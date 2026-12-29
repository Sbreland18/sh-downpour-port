        // Part of the class in script_test.cpp: the screens of the interface and their manager.

        // Screens that are opened, wait, get the keys, are closed and go, one thing after another, with what the player could be in
        void RunScreens(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            const Native::DefinitionId managers = m_program.Find(u"OurGameGFx.OurGFxGuiManager"), screens = m_program.Find(u"OurGameGFx.GuiScreen"), main_menu = m_program.Find(u"SHGame.GuiScreen_Frontend"), puzzle = m_program.Find(u"SHGame.GuiScreen_Puzzle");
            ScriptObject* manager = nullptr;
            std::vector<ScriptObject*> kinds, rest;
            for (const auto& [at, o] : m_by_address)
                if (o->type && !m_world.IsClassDefault(*o) && m_to_guest.contains(o) && m_to_guest.at(o) == at)
                {
                    if (m_program.IsA(o->type->id, managers))
                        manager = o;
                    else if (m_program.IsA(o->type->id, screens) && o->path.find(u"GuiManager") == std::u16string::npos)
                        (m_program.IsA(o->type->id, main_menu) || m_program.IsA(o->type->id, puzzle) ? rest : kinds).push_back(o);
                }
            if (!manager)
                return;
            const uint32_t manager_at = m_to_guest.at(manager);
            kinds.insert(kinds.end(), rest.begin(), rest.end());
            const uint32_t plain = uint32_t(kinds.size() - rest.size());
            if (kinds.empty())
                return;
            enum What : uint8_t { kTick, kOpen, kClose, kFocus, kArrange, kClean, kAsk, kScenery };
            struct Step { What what; uint32_t which, value; float seconds; };
            struct Look { uint32_t flags; uint8_t hud, layout; bool hides; };
            constexpr std::pair<const char16_t*, uint32_t> kFlags[] = { { u"bHideOtherScreens", 0x80000000 }, { u"bVisibleAlways", 0x40000000 }, { u"bPauseGame", 0x20000000 }, { u"bCaptureInput", 0x10000000 }, { u"bUserCanCloseScreen", 0x08000000 } };
            constexpr float kSeconds[] = { 0.0f, 0.03f, 0.1f, 0.25f, 0.6f, 5.0f };
            const uint32_t sounds_turn = 0x829F8E20, slots = Read32(manager_at);
            PPCFunc* const usual_turn = PPC_LOOKUP_FUNC(GuestMemory::Base(), sounds_turn);
            uint32_t good = 0, bad = 0, left = 0;
            uint64_t opened = 0;
            std::map<std::string, uint32_t> reasons;
            static std::vector<uint32_t> theirs;
            for (uint32_t round = 0; round < m_rounds; round++)
            {
                m_shown = bad ? m_show : 0, g_running = "screens", g_arena = kArena;
                m_random.seed(round);
                std::vector<Look> looks;
                for (size_t i = 0; i < kinds.size(); i++)
                    looks.push_back({ Pick(32) | (Pick(2) ? 8 : 0), uint8_t(Pick(3)), uint8_t(Pick(5)), Pick(4) == 0 });
                std::vector<Step> steps;
                for (uint32_t i = 2 + Pick(9); i--;)
                {
                    constexpr What kWhat[] = { kTick, kTick, kTick, kTick, kTick, kOpen, kOpen, kOpen, kOpen, kClose, kClose, kFocus, kArrange, kClean, kAsk, kScenery };
                    const What what = kWhat[Pick(uint32_t(std::size(kWhat)))];
                    steps.push_back({ what == kClean && Pick(3) ? kTick : what, plain && Pick(12) ? Pick(plain) : Pick(uint32_t(kinds.size())), Pick(2), kSeconds[Pick(uint32_t(std::size(kSeconds)))] });
                }
                const bool dead = Pick(6) == 0;
                ScriptObject* const player = Native::FirstPlayer(m_machine, m_engine);
                ScriptObject* const body = player ? Native::Field<ScriptObject*>(m_machine, *player, u"Pawn") : nullptr;
                std::vector<uint32_t> ours;
                theirs.clear();
                const auto native = [&] {
                    m_engine.sounds_now = [&](bool on) { ours.push_back(on); };
                    for (size_t i = 0; i < kinds.size(); i++)
                    {
                        for (size_t k = 0; k < std::size(kFlags); k++)
                            Native::Field<bool>(m_machine, *kinds[i], kFlags[k].first) = (looks[i].flags >> k & 1) != 0;
                        Native::Field<uint8_t>(m_machine, *kinds[i], u"HudAppearenceUpdate") = looks[i].hud, Native::Field<uint8_t>(m_machine, *kinds[i], u"HudLayoutType") = looks[i].layout;
                        Native::Field<bool>(m_machine, *kinds[i], u"bHideHudCompletely") = looks[i].hides;
                    }
                    if (dead && body)
                        Native::Field<int32_t>(m_machine, *body, u"Health") = 0;
                    for (const Step& s : steps)
                        switch (s.what)
                        {
                        case kTick: Native::TickScreens(m_machine, m_engine, *manager, s.seconds); break;
                        case kOpen: opened += Native::OpenScreen(m_machine, m_engine, *manager, kinds[s.which], nullptr) != nullptr; break;
                        case kClose: Native::CloseScreen(m_machine, m_engine, *manager, kinds[s.which], s.value != 0); break;
                        case kFocus: Native::FocusScreen(m_machine, *manager, kinds[s.which], s.value != 0); break;
                        case kArrange: Native::ArrangeScreens(m_machine, m_engine, *manager, Native::ScreenState::Open); break;
                        case kClean: Native::CloseAllScreens(m_machine, m_engine, *manager); break;
                        case kAsk: Native::ResizeArray(Native::ElementOf(m_machine, *manager, u"Dialogs"), Native::Field<Native::ScriptArray>(m_machine, *manager, u"Dialogs"), int32_t(s.value)), Native::Field<bool>(m_machine, *manager, u"bNeedAdjustScreensStates") = true; break;
                        case kScenery: Native::Field<bool>(m_machine, *manager, u"bSceneryActionInProgress") = s.value != 0, Native::Field<bool>(m_machine, *manager, u"bNeedAdjustScreensStates") = true; break;
                        }
                };
                const auto original = [&]() -> uint32_t {
                    PPC_LOOKUP_FUNC(GuestMemory::Base(), sounds_turn) = [](PPCContext& ctx, uint8_t*) { theirs.push_back(ctx.r4.u32 & 0xFF); };
                    const auto bit = [](uint32_t at, uint32_t which, bool on) { Write32(at, on ? Read32(at) | which : Read32(at) & ~which); };
                    for (size_t i = 0; i < kinds.size(); i++)
                    {
                        const uint32_t at = m_to_guest.at(kinds[i]);
                        for (size_t k = 0; k < std::size(kFlags); k++)
                            bit(at + 76, kFlags[k].second, (looks[i].flags >> k & 1) != 0);
                        Write32(at + 160, (Read32(at + 160) & 0xFFFF) | uint32_t(looks[i].hud) << 24 | uint32_t(looks[i].layout) << 16), bit(at + 164, 0x80000000, looks[i].hides);
                    }
                    if (dead && body)
                        Write32(m_to_guest.at(body) + 740, 0);
                    uint32_t code = 0;
                    for (const Step& s : steps)
                    {
                        PPCContext& ctx = NewContext();
                        ctx.r3.u64 = manager_at;
                        uint32_t slot = 0;
                        switch (s.what)
                        {
                        case kTick: slot = 284, ctx.f1.f64 = s.seconds; break;
                        case kOpen: slot = 292, ctx.r4.u64 = m_to_guest.at(kinds[s.which]), ctx.r5.u64 = 0; break;
                        case kClose: slot = 296, ctx.r4.u64 = m_to_guest.at(kinds[s.which]), ctx.r5.u64 = s.value; break;
                        case kFocus: slot = 300, ctx.r4.u64 = m_to_guest.at(kinds[s.which]), ctx.r5.u64 = s.value; break;
                        case kArrange: slot = 316, ctx.r4.u64 = 4; break;
                        case kClean: slot = 304; break;
                        case kAsk: Write32(manager_at + 112, s.value ? Allocate(12) : 0), Write32(manager_at + 116, s.value), Write32(manager_at + 120, s.value), bit(manager_at + 80, 0x80000000, true); break;
                        case kScenery: bit(manager_at + 108, 0x80000000, s.value != 0), bit(manager_at + 80, 0x80000000, true); break;
                        }
                        if (slot)
                            code = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), Read32(slots + slot)));
                        if (code)
                            break;
                    }
                    return code;
                };
                const auto results = [&](const Check&, const Differ& differ) {
                    if (ours != theirs)
                        differ("turns of the sounds", std::to_string(theirs.size()), std::to_string(ours.size()));
                    if (Read32(0x8373F870) != uint32_t(m_engine.quiet_for_screens))
                        differ("screens that want silence", std::to_string(Read32(0x8373F870)), std::to_string(m_engine.quiet_for_screens));
                };
                m_engine.quiet_for_screens = int32_t(Read32(0x8373F870));
                std::string why, shown = "round " + std::to_string(round) + ":";
                for (const Step& s : steps)
                    shown += std::format(" {}({},{},{})", int(s.what), s.which, s.value, s.seconds);
                const int outcome = Both("screens", shown, *manager, round, why, native, original, results);
                PPC_LOOKUP_FUNC(GuestMemory::Base(), sounds_turn) = usual_turn;
                m_engine.sounds_now = nullptr;
                good += outcome == 1, bad += outcome == 0, left += outcome < 0;
                if (outcome < 0)
                    reasons[why]++;
            }
            if (m_list)
                std::printf("screens: %zu kinds, %llu opened\n", kinds.size(), static_cast<unsigned long long>(opened));
            Report("screens", good, bad, left, reasons, functions, compared, untested, wrong, runs, abandoned, missing);
        }
