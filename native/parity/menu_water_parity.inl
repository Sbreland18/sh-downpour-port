// Part of ParityTest (script_test.cpp): turns of actors that are only there to be looked at. None of the snapshots has one, so the values that their classes begin
// with are used, with the surface of the level's own water if there is some.

        void RunMenuWater(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            ScriptObject* const info = Native::Steps::WorldInfo(m_engine);
            ScriptObject* const controller = Native::FirstPlayer(m_machine, m_engine);
            const std::vector<ScriptObject*> films = m_live[m_program.Find(u"Engine.CameraActor")], materials = m_live[m_program.Find(u"Engine.MaterialInterface")], systems = m_live[m_program.Find(u"Engine.ParticleSystem")];
            std::vector<ScriptObject*> surfaces;
            for (const auto& [c, w] : WatersThere())
                surfaces.push_back(const_cast<ScriptObject*>(c));
            std::sort(surfaces.begin(), surfaces.end(), [](const ScriptObject* a, const ScriptObject* b) { return a->path < b->path; });
            if (!controller || materials.empty())
                return;
            for (const bool shaft : { false, true })
            {
                ScriptObject& me = *m_machine.Use(m_machine.DefaultObject(Native::Persons::ClassObject(m_machine, m_program.Find(shaft ? u"SHGame.SHVolumetricActor" : u"SHGame.SHMenuFluidSurfaceActor"))));
                const std::string title = shaft ? "turns of shafts of light" : "turns of the menu's water";
                uint32_t good = 0, bad = 0, left = 0;
                uint64_t fallen = 0;
                std::map<std::string, uint32_t> reasons;
                for (uint32_t round = g_from; round < g_from + m_rounds; round++)
                {
                    m_shown = bad >= 3 ? m_show : 0, g_running = title.c_str(), g_arena = kArena;
                    m_random.seed(round);
                    m_engine.memories = Memories();
                    std::vector<Put> puts;
                    const auto set = [&](ScriptObject& o, const char16_t* name) -> std::byte* {
                        const ObjectVariable& v = Native::VariableOf(m_machine, *o.type, name);
                        puts.push_back({ &o, &v, std::make_unique<Block>(v) });
                        Native::CopyValue(v, puts.back().value->data, o.data + v.offset);
                        return puts.back().value->data;
                    };
                    const auto some = [&](float low, float high) { return low + (high - low) * float(Pick(10001)) * 1e-4f; };
                    const auto any = [&](const std::vector<ScriptObject*>& all) { return all.empty() ? nullptr : m_machine.Use(all[Pick(uint32_t(all.size()))]); };
                    std::vector<std::pair<float, float>> times(1 + Pick(5)); // what time it is, and how long the frame took
                    float now = some(0, 100);
                    for (auto& [at, lasts] : times)
                        lasts = Pick(6) ? some(0.005f, 0.1f) : some(0, 1.2f), at = now += lasts;
                    As<Native::Vector>(set(me, u"Location")) = { some(-3000, 3000), some(-3000, 3000), some(-500, 500) };
                    As<ScriptObject*>(set(*controller, u"ViewTarget")) = Pick(2) ? any(films) : controller;
                    if (Pick(12) == 0)
                        As<ScriptObject*>(set(*info, u"Game")) = nullptr;
                    if (Pick(12) == 0)
                        As<ScriptObject*>(set(*controller, u"PlayerCamera")) = nullptr;
                    if (shaft)
                    {
                        As<Native::Vector>(set(me, u"GlowColor")) = { some(0, 3), some(0, 3), some(0, 3) };
                        for (const char16_t* name : { u"GlowSize", u"ShadowsIntensity", u"GradientPower" })
                            As<float>(set(me, name)) = some(0, 5);
                        As<uint8_t>(set(me, u"GameDetailMode")) = uint8_t(Pick(3)), As<uint8_t>(set(me, u"CutsceneDetailMode")) = uint8_t(Pick(3)), As<uint8_t>(set(me, u"CurrentDetailMode")) = uint8_t(Pick(3));
                        std::byte* const all = set(me, u"VolumetricMaterials");
                        for (size_t i = 0; i < 3; i++)
                            reinterpret_cast<ScriptObject**>(all)[i] = Pick(6) ? any(materials) : nullptr;
                    }
                    else
                    {
                        if (!surfaces.empty())
                            As<ScriptObject*>(set(me, u"FluidComponent")) = any(surfaces);
                        if (Pick(4) == 0)
                            As<ScriptObject*>(set(me, u"SplashParticle")) = Pick(3) ? any(systems) : nullptr;
                        As<bool>(set(me, u"LinkRainDropSimulationToCameraPosition")) = Pick(2);
                        As<float>(set(me, u"LinkedCameraSimulationRadius")) = some(0, 800), As<float>(set(me, u"RainDropDelay")) = Pick(3) ? some(0, 0.1f) : some(0, 2), As<float>(set(me, u"RainDropFallDelay")) = some(0, 1);
                        As<float>(set(me, u"RaindropStrength")) = some(-20, 20), As<float>(set(me, u"RaindropRadius")) = some(1, 60), As<float>(set(me, u"WaveStrength")) = some(0, 100);
                        As<float>(set(me, u"LastTimeDropGenerated")) = now - some(0, 3);
                        ScriptArray &drops = As<ScriptArray>(set(me, u"Impulses")), &waves = As<ScriptArray>(set(me, u"WavesState"));
                        Native::ResizeArray(Native::ElementOf(m_machine, me, u"Impulses"), drops, int32_t(Pick(6)));
                        for (int32_t i = 0; i < drops.count; i++)
                        {
                            float* const one = reinterpret_cast<float*>(drops.data) + size_t(i) * 6;
                            for (size_t k = 0; k < 3; k++)
                                one[k] = some(-3000, 3000);
                            one[3] = some(2, 100), one[4] = some(-20, 20), one[5] = times.front().first - some(0, 2);
                        }
                        Native::ResizeArray(Native::ElementOf(m_machine, me, u"WavesState"), waves, int32_t(Pick(4)));
                        for (int32_t i = 0; i < waves.count; i++)
                            reinterpret_cast<float*>(waves.data)[i] = some(0, 1.1f);
                        fallen += uint64_t(drops.count);
                    }
                    float& clock = Native::Field<float>(m_machine, *info, u"TimeSeconds");
                    const uint32_t clock_at = m_to_guest.at(info) + Guest(Native::VariableOf(m_machine, *info->type, u"TimeSeconds")).offset;
                    const uint32_t extra = Pick(4); // what scripts do first: 1 begin, 2 another delay, 3 another wave
                    const float delay = some(0, 1);
                    const auto native = [&] {
                        PutNatively(puts);
                        if (!shaft && extra)
                        {
                            const Native::ScriptFunction& f = m_machine.Function(m_program.Find(std::array{ u"SHGame.SHMenuFluidSurfaceActor.Init", u"SHGame.SHMenuFluidSurfaceActor.SetRaindropDelay", u"SHGame.SHMenuFluidSurfaceActor.ActivateWaveSimulation" }[extra - 1]));
                            Block locals(*f.type);
                            if (extra == 2)
                                As<float>(locals.data + f.parameters[0]->offset) = delay;
                            m_machine.Call(me, f, locals.data, nullptr, 8);
                        }
                        for (const auto& [at, lasts] : times)
                            clock = at, Native::TickActor(m_machine, m_engine, me, lasts);
                    };
                    const auto original = [&]() -> uint32_t {
                        PutInOriginal(puts);
                        Write32(0x837A963C, 0);
                        const uint32_t self = m_to_guest.at(&me);
                        const auto run = [&](uint32_t slot, float value) {
                            PPCContext& ctx = NewContext();
                            ctx.r3.u64 = self, ctx.r5.u64 = 2, ctx.f1.f64 = double(value);
                            return RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), Read32(Read32(self) + slot)));
                        };
                        if (!shaft && extra)
                            if (const uint32_t code = run(884 + extra * 4, delay))
                                return code;
                        for (const auto& [at, lasts] : times)
                        {
                            Write32(clock_at, std::bit_cast<uint32_t>(at));
                            if (const uint32_t code = run(380, lasts))
                                return code;
                        }
                        return 0;
                    };
                    std::string why;
                    const int outcome = Both(title.c_str(), "round " + std::to_string(round) + ", " + std::to_string(times.size()) + " turns", me, round, why, native, original, [&](const Check&, const Differ& differ) { CompareWaters(differ); });
                    good += outcome == 1, bad += outcome == 0, left += outcome < 0;
                    if (outcome < 0)
                        reasons[why]++;
                }
                if (m_list && !shaft)
                    std::printf("the menu's water: %zu surfaces, %llu drops in the air\n", surfaces.size(), static_cast<unsigned long long>(fallen));
                Report(title.c_str(), good, bad, left, reasons, functions, compared, untested, wrong, runs, abandoned, missing);
            }
        }
