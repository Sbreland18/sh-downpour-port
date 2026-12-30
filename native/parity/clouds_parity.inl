        // Part of the class in script_test.cpp: the clouds over the screen.

        // Clouds come, change, hide and go, one thing after another. Whether one has done its last move is set on both sides, as the renderer's part of them does not run.
        void RunClouds(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            const Native::DefinitionId managers = m_program.Find(u"SHGame.CloudManager");
            ScriptObject* clouds = nullptr;
            for (const auto& [at, o] : m_by_address)
                if (o->type && !m_world.IsClassDefault(*o) && m_to_guest.contains(o) && m_to_guest.at(o) == at && m_program.IsA(o->type->id, managers))
                    clouds = o;
            if (!clouds)
                return;
            const uint32_t clouds_at = m_to_guest.at(clouds);
            constexpr const char16_t* kNames[] = { u"SHHudMovie", u"Tips", u"Objectives", u"Map", u"None", u"Diary" };
            enum What : uint8_t { kTick, kAdd, kChange, kRelease, kShow, kShowAll, kFinish };
            struct Step { What what; uint32_t name, on; std::array<float, 6> numbers; };
            uint32_t good = 0, bad = 0, left = 0;
            uint64_t gone = 0;
            std::map<std::string, uint32_t> reasons;
            for (uint32_t round = 0; round < m_rounds; round++)
            {
                m_shown = bad ? m_show : 0, g_running = "clouds", g_arena = kArena;
                m_random.seed(round);
                std::vector<Step> steps;
                for (uint32_t i = 3 + Pick(18); i--;)
                {
                    constexpr What kWhat[] = { kTick, kTick, kTick, kTick, kAdd, kAdd, kChange, kChange, kRelease, kRelease, kShow, kShowAll, kFinish, kFinish, kFinish };
                    Step one{ kWhat[Pick(uint32_t(std::size(kWhat)))], Pick(uint32_t(std::size(kNames))), Pick(2), {} };
                    for (float& number : one.numbers)
                        number = float(Pick(16)) / 10.0f - 0.3f;
                    one.numbers[0] = one.what == kTick ? std::fabs(one.numbers[0]) : one.numbers[0];
                    steps.push_back(one);
                }
                const auto native = [&] {
                    for (const Step& s : steps)
                    {
                        const ScriptName name = m_machine.NameFrom(kNames[s.name]);
                        const Native::CloudPlace from{ s.numbers[0], s.numbers[1] }, to{ s.numbers[2], s.numbers[3] };
                        const auto& all = Native::Field<Native::ScriptArray>(m_machine, *clouds, u"CloudComponents");
                        const int32_t before = all.count;
                        switch (s.what)
                        {
                        case kTick: Native::TickClouds(m_machine, m_engine, *clouds, s.numbers[0]); break;
                        case kAdd: Native::AddCloud(m_machine, m_engine, *clouds, name, from, to); break;
                        case kChange: Native::ChangeCloud(m_machine, *clouds, name, from, to, s.numbers[4], s.numbers[5]); break;
                        case kRelease: Native::ReleaseCloud(m_machine, m_engine, *clouds, name); break;
                        case kShow: Native::ShowCloud(m_machine, *clouds, name, s.on != 0); break;
                        case kShowAll: Native::ShowClouds(m_machine, m_engine, *clouds, s.on != 0); break;
                        case kFinish:
                            if (all.count)
                                Native::Field<bool>(m_machine, *Native::Steps::At(all, int32_t(s.name) % all.count), u"bInterpolationFinished") = s.on != 0;
                            break;
                        }
                        gone += s.what != kAdd && all.count < before;
                    }
                };
                const auto original = [&]() -> uint32_t {
                    for (const Step& s : steps)
                    {
                        PPCContext& ctx = NewContext();
                        ctx.r3.u64 = clouds_at, ctx.r4.u64 = uint64_t(GuestIndex(kNames[s.name])) << 32;
                        ctx.f1.f64 = s.numbers[0], ctx.f2.f64 = s.numbers[1], ctx.f3.f64 = s.numbers[2], ctx.f4.f64 = s.numbers[3], ctx.f5.f64 = s.numbers[4], ctx.f6.f64 = s.numbers[5];
                        uint32_t function = 0;
                        switch (s.what)
                        {
                        case kTick: function = 0x82AED7A8; break;
                        case kAdd: function = 0x82AF7510; break;
                        case kChange: function = 0x82AED298; break;
                        case kRelease: function = 0x82AED220; break;
                        case kShow: function = 0x82AED358, ctx.r5.u64 = s.on; break;
                        case kShowAll: function = 0x82AED998, ctx.r4.u64 = s.on; break;
                        case kFinish:
                            if (const uint32_t count = Read32(clouds_at + 84))
                            {
                                const uint32_t cloud = Read32(Read32(clouds_at + 80) + 4 * (s.name % count));
                                Write32(cloud + 324, (Read32(cloud + 324) & 0x7FFFFFFF) | s.on << 31);
                            }
                            break;
                        }
                        if (function)
                            if (const uint32_t code = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), function)))
                                return code;
                    }
                    return 0;
                };
                std::string why, shown = "round " + std::to_string(round) + ":";
                for (const Step& s : steps)
                    shown += std::format(" {}({},{},{})", int(s.what), s.name, s.on, s.numbers[0]);
                const auto before = m_engine.drawn_before_interface;
                const int outcome = Both("clouds", shown, *clouds, round, why, native, original, [](const Check&, const Differ&) {});
                m_engine.drawn_before_interface = before;
                good += outcome == 1, bad += outcome == 0, left += outcome < 0;
                if (outcome < 0)
                    reasons[why]++;
            }
            if (m_list)
                std::printf("clouds: %llu went\n", static_cast<unsigned long long>(gone));
            Report("clouds", good, bad, left, reasons, functions, compared, untested, wrong, runs, abandoned, missing);
        }
