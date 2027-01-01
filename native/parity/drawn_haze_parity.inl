// Part of ParityTest (script_test.cpp): fog that fills a shape, as it is drawn. What its shaders hear of how dense it is.

        void RunDrawnHaze(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            constexpr uint32_t kNothing = 0x82A0BD40;
            const auto put = [](uint32_t at, float value) { Write32(at, std::bit_cast<uint32_t>(value)); };
            const auto get = [](uint32_t at) { return std::bit_cast<float>(Read32(at)); };
            std::mt19937 numbers(23);
            const auto between = [&](float low, float high) { return std::uniform_real_distribution<float>(low, high)(numbers); };
            struct Kind
            {
                const char* title;
                const char16_t *name, *density;
                uint32_t make; // what the picture knows of it
            };
            for (const Kind& kind : { Kind{ "fog that is as dense everywhere in its shape", u"Engine.FogVolumeConstantDensityComponent", u"Density", 0x823E4158 },
                                      Kind{ "fog that grows denser under a plane", u"Engine.FogVolumeLinearHalfspaceDensityComponent", u"PlaneDistanceFactor", 0x823E42F0 },
                                      Kind{ "fog that fills a ball", u"Engine.FogVolumeSphericalDensityComponent", u"MaxDensity", 0x823E4468 } })
            {
                uint32_t good = 0, bad = 0, left = 0;
                std::map<std::string, uint32_t> reasons;
                ScriptObject* const world = m_live[m_program.Find(u"Engine.WorldInfo")].front();
                ScriptObject& fog = *m_machine.MakeObject(m_program.Find(kind.name), world, {}, nullptr);
                ScriptObject& shape = *m_machine.MakeObject(m_program.Find(u"Engine.StaticMeshComponent"), world, {}, nullptr);
                Native::Field<ScriptObject*>(m_machine, shape, u"FogVolumeComponent") = &fog;
                for (uint32_t round = 0; round < 2000; round++)
                {
                    g_arena = kArena, g_watching = true;
                    const uint32_t guest = Allocate(256), of = Allocate(512), table = Allocate(512), view = Allocate(4176), out = Allocate(32);
                    Write32(of, table);
                    for (uint32_t i = 0; i < 128; i++)
                        Write32(table + 4 * i, kNothing);
                    const Native::Vector eye{ between(-60000, 60000), between(-60000, 60000), between(-9000, 9000) };
                    put(view + 576, -eye.x), put(view + 580, -eye.y), put(view + 584, -eye.z);
                    const float density = round % 9 ? between(0, round % 2 ? 0.001f : 3.0f) : round % 2 ? 0.0f : -1.0f, start = between(0, 1000);
                    Native::Field<float>(m_machine, fog, kind.density) = density, put(guest + 148, density);
                    Native::Field<float>(m_machine, fog, u"StartDistance") = start, put(guest + 132, start);
                    const float where[4] = { between(-60000, 60000), between(-60000, 60000), between(-9000, 9000), between(10, 5000) };
                    if (kind.make == 0x823E42F0)
                    {
                        Native::Vector up{ between(-1, 1), between(-1, 1), between(-1, 1) };
                        up.Normalize();
                        const Native::Members plane = Native::Inside(m_machine, fog, u"HalfspacePlane");
                        plane.Get<float>(u"X") = up.x, plane.Get<float>(u"Y") = up.y, plane.Get<float>(u"Z") = up.z, plane.Get<float>(u"W") = where[2];
                        put(guest + 160, up.x), put(guest + 164, up.y), put(guest + 168, up.z), put(guest + 172, where[2]);
                    }
                    else if (kind.make == 0x823E4468)
                    {
                        Native::Field<Native::Vector>(m_machine, fog, u"SphereCenter") = { where[0], where[1], where[2] }, Native::Field<float>(m_machine, fog, u"SphereRadius") = where[3];
                        put(guest + 152, where[0]), put(guest + 156, where[1]), put(guest + 160, where[2]), put(guest + 164, where[3]);
                    }
                    PPCContext& makes = NewContext();
                    makes.r3.u64 = guest, makes.r4.u64 = of;
                    uint32_t code = RunOriginal(makes, PPC_LOOKUP_FUNC(GuestMemory::Base(), kind.make));
                    const uint32_t made = makes.r3.u32;
                    const std::optional<Native::Scene::Haze> haze = Native::Scene::HazeOf(m_machine, shape, eye);
                    std::vector<std::pair<float, float>> values{ { float(made != 0), float(haze.has_value()) } };
                    if (!code && made && haze)
                    {
                        for (const auto& [slot, mine] : { std::pair(8u, &haze->first), std::pair(12u, &haze->second) })
                        {
                            PPCContext& asks = NewContext();
                            asks.r3.u64 = out, asks.r4.u64 = made, asks.r5.u64 = view;
                            code = code ? code : RunOriginal(asks, PPC_LOOKUP_FUNC(GuestMemory::Base(), Read32(Read32(made) + slot)));
                            for (uint32_t i = 0; i < 4; i++)
                                values.push_back({ get(out + 4 * i), (*mine)[i] });
                        }
                        PPCContext& most = NewContext();
                        most.r3.u64 = made;
                        code = code ? code : RunOriginal(most, PPC_LOOKUP_FUNC(GuestMemory::Base(), Read32(Read32(made) + 16)));
                        values.push_back({ float(most.f1.f64), haze->most }), values.push_back({ get(made + 60), haze->start });
                    }
                    g_watching = false;
                    PutBack();
                    if (code)
                    {
                        left++, reasons["the original did not end"]++;
                        continue;
                    }
                    const auto other = std::ranges::find_if(values, [](const auto& both) { return both.first != both.second; });
                    good += other == values.end(), bad += other != values.end();
                    if (other != values.end() && bad <= m_show)
                        std::printf("%s: value %zu is %.9g, natively %.9g\n", kind.title, size_t(other - values.begin()), other->first, other->second);
                }
                ForgetNewObjects();
                Report(kind.title, good, bad, left, reasons, functions, compared, untested, wrong, runs, abandoned, missing);
            }
        }
