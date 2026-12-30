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

        // Texts over the screen: they begin, change with the time, and go by themselves or because somebody says so.
        void RunTexts(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            const auto one_of = [&](const char16_t* cls) -> ScriptObject* {
                const auto& all = m_live[m_program.Find(cls)];
                ScriptObject* const o = all.empty() ? nullptr : all[Pick(uint32_t(all.size()))];
                return o && m_to_guest.contains(o) ? o : nullptr;
            };
            ScriptObject *const clouds = one_of(u"SHGame.OnScreenTextManager"), *const info = m_engine.levels.empty() ? nullptr : m_engine.levels[0].actors[0];
            ScriptObject* const effects[] = { m_world.Find(u"SHGame.Default__OnScreenHorizontalBlurTextEffect"), m_world.Find(u"SHGame.Default__OnScreenHorizontalFadeTextEffect"), m_world.Find(u"SHGame.Default__OnScreenTextEffect") };
            if (!clouds || !info)
                return;
            for (ScriptObject* const effect : effects)
                if (!effect || !m_to_guest.contains(effect))
                    return;
            constexpr const char16_t* kNames[] = { u"Objectives", u"Diary", u"Tips", u"None" };
            enum What : uint8_t { kTick, kBegin, kAdd, kRemove, kRemoveEffect, kEnded };
            struct Step { What what; uint32_t name, effect; bool by_itself; float seconds; };
            uint32_t good = 0, bad = 0, left = 0;
            uint64_t painted = 0, gone = 0;
            std::map<std::string, uint32_t> reasons;
            for (uint32_t round = 0; round < m_rounds; round++)
            {
                m_shown = bad ? m_show : 0, g_running = "texts", g_arena = kArena;
                m_random.seed(round);
                std::vector<Put> puts;
                const auto set = [&](ScriptObject& o, const char16_t* name) {
                    const ObjectVariable& v = Native::VariableOf(m_machine, *o.type, name);
                    puts.push_back({ &o, &v, std::make_unique<Block>(v) });
                    return puts.back().value->data;
                };
                for (uint32_t i = 0; i < 3; i++)
                {
                    As<ScriptObject*>(set(*effects[i], u"RenderTarget")) = Pick(20) ? one_of(u"Engine.TextureRenderTarget2D") : nullptr;
                    As<ScriptObject*>(set(*effects[i], u"MaterialInstanceTemplate")) = one_of(u"Engine.MaterialInstanceConstant");
                    if (i == 2)
                        continue;
                    for (const char16_t* const time : { u"FadeInDuration", u"TextDuration", u"FadeOutDuration" })
                        As<float>(set(*effects[i], time)) = float(Pick(8)) * 0.25f;
                    const uint32_t colour = m_random();
                    std::memcpy(set(*effects[i], u"TextColor"), &colour, 4);
                    if (i == 0)
                        As<float>(set(*effects[i], u"MaxBlurAmmount")) = float(Pick(40)) * 0.1f, As<float>(set(*effects[i], u"BlurFilterScale")) = float(Pick(9)) * 0.125f, As<float>(set(*effects[i], u"OuterBlurDarkeningAmmount")) = float(Pick(9)) * 0.01f;
                    else
                        *reinterpret_cast<uint8_t*>(set(*effects[i], u"Direction")) = uint8_t(Pick(3));
                }
                std::vector<Step> steps;
                for (uint32_t i = 0; i < 3; i++)
                    if (Pick(12))
                        steps.push_back({ kBegin, i, i, false, 0.0f });
                for (uint32_t i = 4 + Pick(24); i--;)
                {
                    constexpr What kWhat[] = { kTick, kTick, kTick, kTick, kTick, kTick, kAdd, kAdd, kBegin, kRemove, kRemoveEffect, kEnded };
                    steps.push_back({ kWhat[Pick(uint32_t(std::size(kWhat)))], Pick(40) ? Pick(3) : 3, Pick(5) % 3, Pick(2) != 0, float(Pick(12)) * 0.07f });
                }
                std::vector<std::string> ours;
                std::string our_ends, their_ends;
                std::vector<std::pair<ScriptObject*, std::array<float, 3>>> made;
                const auto at_theirs = [&](ScriptObject& o) { return m_to_guest.contains(&o) ? std::format("{:x}", m_to_guest.at(&o)) : std::string("new"); };
                m_engine.clear_picture = [&](ScriptObject& picture) { ours.push_back("clear " + at_theirs(picture)); };
                m_engine.blur_picture = [&](ScriptObject& from, ScriptObject& to, float blur, float scale, float darkening) { ours.push_back(std::format("blur {} to {} {:a} {:a} {:a}", at_theirs(from), at_theirs(to), blur, scale, darkening)); };
                const auto native = [&] {
                    PutNatively(puts);
                    for (const Step& s : steps)
                    {
                        const ScriptName name = m_machine.NameFrom(kNames[s.name]);
                        ScriptObject& effect = *m_machine.Use(effects[s.effect]);
                        const int32_t before = Native::Field<ScriptArray>(m_machine, *clouds, u"ActiveTexts").count;
                        Native::Field<float>(m_machine, *info, u"RealTimeSeconds") += s.seconds;
                        switch (s.what)
                        {
                        case kTick: Native::TickTexts(m_machine, m_engine, *clouds, s.seconds); break;
                        case kBegin: m_machine.Tell(effect, u"Initialize", name); break;
                        case kAdd: Native::AddText(m_machine, m_engine, *clouds, name, effect, s.by_itself); break;
                        case kRemove: Native::RemoveText(m_machine, m_engine, *clouds, name); break;
                        case kRemoveEffect: Native::RemoveText(m_machine, m_engine, *clouds, effect); break;
                        case kEnded: our_ends += m_machine.AskWith(effect, u"HasEnded") ? '1' : '0'; break;
                        }
                        gone += s.what == kTick && Native::Field<ScriptArray>(m_machine, *clouds, u"ActiveTexts").count < before;
                    }
                };
                const auto original = [&]() -> uint32_t {
                    g_painted.clear();
                    PutInOriginal(puts);
                    Write32(0x837A963C, 0); // what the renderer is to do is done at once
                    const uint32_t clouds_at = m_to_guest.at(clouds), time = m_to_guest.at(info) + 920;
                    for (const Step& s : steps)
                    {
                        Write32(time, std::bit_cast<uint32_t>(std::bit_cast<float>(Read32(time)) + s.seconds));
                        PPCContext& ctx = NewContext();
                        const uint32_t effect = m_to_guest.at(effects[s.effect]);
                        const uint64_t name = uint64_t(GuestIndex(kNames[s.name])) << 32;
                        uint32_t self = clouds_at, slot = 0;
                        ctx.f1.f64 = s.seconds;
                        switch (s.what)
                        {
                        case kTick: slot = 296; break;
                        case kBegin: self = effect, slot = 284, ctx.r4.u64 = name; break;
                        case kAdd: slot = 300, ctx.r4.u64 = name, ctx.r5.u64 = effect, ctx.r6.u64 = s.by_itself; break;
                        case kRemove: slot = 308, ctx.r4.u64 = name; break;
                        case kRemoveEffect: slot = 304, ctx.r4.u64 = effect; break;
                        case kEnded: self = effect, slot = 304; break;
                        }
                        ctx.r3.u64 = self;
                        if (const uint32_t code = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), Read32(Read32(self) + slot))))
                            return code;
                        if (s.what == kEnded)
                            their_ends += ctx.r3.u32 ? '1' : '0';
                    }
                    return 0;
                };
                std::string why, shown = "round " + std::to_string(round) + ":";
                for (const Step& s : steps)
                    shown += std::format(" {}({},{},{},{})", int(s.what), s.name, s.effect, s.by_itself, s.seconds);
                const int outcome = Both("texts", shown, *clouds, round, why, native, original, [&](const Check&, const Differ& differ) {
                    const auto joined = [&](const std::vector<std::string>& all) {
                        std::string text;
                        for (std::string one : all)
                        {
                            if (const size_t to = one.find(" to "); to != std::string::npos) // a picture that is made by this run
                                one.replace(to + 4, one.find(' ', to + 4) - to - 4, "new");
                            text += one + "; ";
                        }
                        return text;
                    };
                    if (joined(g_painted) != joined(ours))
                        differ("what is painted", joined(g_painted), joined(ours));
                    if (their_ends != our_ends)
                        differ("which texts are over", their_ends, our_ends);
                    painted += g_painted.size();
                });
                m_engine.clear_picture = nullptr, m_engine.blur_picture = nullptr;
                good += outcome == 1, bad += outcome == 0, left += outcome < 0;
                if (outcome < 0)
                    reasons[why]++;
            }
            if (m_list)
                std::printf("texts: %llu things painted, %llu went by themselves\n", static_cast<unsigned long long>(painted), static_cast<unsigned long long>(gone));
            Report("texts", good, bad, left, reasons, functions, compared, untested, wrong, runs, abandoned, missing);
        }
