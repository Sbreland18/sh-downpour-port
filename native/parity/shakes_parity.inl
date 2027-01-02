        // Part of the class in script_test.cpp: how fast the motors of a gamepad turn, over some turns. 829D8448
        void RunShakes(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            ScriptObject* const controller = Native::FirstPlayer(m_machine, m_engine);
            ScriptObject* const manager = controller ? m_machine.Use(Native::Field<ScriptObject*>(m_machine, *controller, u"ForceFeedbackManager")) : nullptr;
            const std::vector<ScriptObject*> waves = m_live[m_program.Find(u"Engine.ForceFeedbackWaveform")], actors = m_live[m_program.Find(u"Engine.Pawn")];
            if (!manager || waves.empty() || !m_to_guest.contains(manager))
                return;
            uint32_t good = 0, bad = 0, left = 0;
            uint64_t moving = 0, ended = 0;
            std::map<std::string, uint32_t> reasons;
            for (uint32_t round = g_from; round < g_from + m_rounds * 10; round++)
            {
                m_shown = bad >= 3 ? m_show : 0, g_running = "shakes", g_arena = kArena;
                m_random.seed(round);
                std::vector<Put> puts;
                const auto set = [&](ScriptObject& o, const char16_t* name) -> std::byte* {
                    const ObjectVariable& v = Native::VariableOf(m_machine, *o.type, name);
                    puts.push_back({ &o, &v, std::make_unique<Block>(v) });
                    Native::CopyValue(v, puts.back().value->data, o.data + v.offset);
                    return puts.back().value->data;
                };
                const auto some = [&](float low, float high) { return low + (high - low) * float(Pick(10001)) * 1e-4f; };
                ScriptObject& wave = *m_machine.Use(waves[Pick(uint32_t(waves.size()))]);
                ScriptArray& samples = As<ScriptArray>(set(wave, u"Samples"));
                Native::ResizeArray(Native::ElementOf(m_machine, wave, u"Samples"), samples, int32_t(1 + Pick(4)));
                for (int32_t i = 0; i < samples.count; i++)
                {
                    const Native::Members one = Native::InList(m_machine, wave, u"Samples", samples, i);
                    one.Get<uint8_t>(u"LeftAmplitude") = uint8_t(Pick(8) ? Pick(101) : Pick(256)), one.Get<uint8_t>(u"RightAmplitude") = uint8_t(Pick(101));
                    one.Get<uint8_t>(u"LeftFunction") = uint8_t(Pick(8)), one.Get<uint8_t>(u"RightFunction") = uint8_t(Pick(8)), one.Get<float>(u"Duration") = some(0.01f, 0.5f);
                }
                As<bool>(set(wave, u"bIsLooping")) = Pick(3) == 0;
                As<float>(set(wave, u"MaxWaveformDistance")) = Pick(3) ? some(200, 3000) : 0.0f, As<float>(set(wave, u"WaveformFalloffStartDistance")) = some(0, 800);
                As<ScriptObject*>(set(*manager, u"FFWaveform")) = Pick(12) ? &wave : nullptr;
                As<ScriptObject*>(set(*manager, u"WaveformInstigator")) = Pick(2) && !actors.empty() ? m_machine.Use(actors[Pick(uint32_t(actors.size()))]) : nullptr;
                As<int32_t>(set(*manager, u"CurrentSample")) = int32_t(Pick(uint32_t(samples.count))), As<float>(set(*manager, u"ElapsedTime")) = some(0, 0.3f);
                As<bool>(set(*manager, u"bIsPaused")) = Pick(12) == 0, As<float>(set(*manager, u"ScaleAllWaveformsBy")) = Pick(8) ? some(0.1f, 1.5f) : 0.0f;
                if (ScriptObject* const body = m_machine.Use(Native::Field<ScriptObject*>(m_machine, *controller, u"Pawn")); body && Pick(2))
                {
                    Native::Vector& at = As<Native::Vector>(set(*body, u"Location"));
                    at = { at.x + some(-2500, 2500), at.y + some(-2500, 2500), at.z + some(-300, 300) };
                }
                std::vector<float> turns(1 + Pick(12));
                for (float& lasts : turns)
                    lasts = Pick(6) ? some(0.005f, 0.05f) : some(0.1f, 0.6f);
                std::vector<Native::Gamepads::Shaking> ours, theirs;
                const auto native = [&] {
                    PutNatively(puts);
                    for (const float lasts : turns)
                        ours.push_back(Native::ShakingOf(m_machine, *manager, lasts));
                    ended += !Native::Field<ScriptObject*>(m_machine, *manager, u"FFWaveform");
                };
                const auto original = [&]() -> uint32_t {
                    PutInOriginal(puts);
                    const uint32_t out = Allocate(8);
                    for (const float lasts : turns)
                    {
                        PPCContext& ctx = NewContext();
                        ctx.r3.u64 = m_to_guest.at(manager), ctx.r5.u64 = out, ctx.r6.u64 = out + 2, ctx.f1.f64 = double(lasts);
                        if (const uint32_t code = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), 0x829D8448)))
                            return code;
                        theirs.push_back({ GuestMemory::Read16(out), GuestMemory::Read16(out + 2) });
                    }
                    return 0;
                };
                std::string why;
                const int outcome = Both("shakes", "round " + std::to_string(round) + ", " + std::to_string(turns.size()) + " turns", *manager, round, why, native, original, [&](const Check&, const Differ& differ) {
                    for (size_t i = 0; i < ours.size() && i < theirs.size(); i++)
                    {
                        moving += ours[i] != Native::Gamepads::Shaking{};
                        for (size_t k = 0; k < 2; k++)
                            if (ours[i][k] != theirs[i][k])
                                differ("turn " + std::to_string(i) + (k ? ", right" : ", left"), std::to_string(theirs[i][k]), std::to_string(ours[i][k]));
                    }
                });
                good += outcome == 1, bad += outcome == 0, left += outcome < 0;
                if (outcome < 0)
                    reasons[why]++;
            }
            if (m_list)
                std::printf("shakes: %zu ways, %llu times the motors turned, %llu times it was over\n", waves.size(), static_cast<unsigned long long>(moving), static_cast<unsigned long long>(ended));
            Report("shakes", good, bad, left, reasons, functions, compared, untested, wrong, runs, abandoned, missing);
        }
