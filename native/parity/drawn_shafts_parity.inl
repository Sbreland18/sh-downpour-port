// Part of ParityTest (script_test.cpp): shafts of light. The original's whole pass for one light: whether it is drawn, and every number that its shaders hear.

        void RunDrawnShafts(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            using Native::Scene::LightShafts;
            const auto put = [](uint32_t at, float value) { Write32(at, std::bit_cast<uint32_t>(value)); };
            std::mt19937 numbers(31);
            const auto between = [&](float low, float high) { return std::uniform_real_distribution<float>(low, high)(numbers); };
            const auto any = [&](uint32_t several) { return uint32_t(numbers() % several); };
            struct Kind
            {
                const char* title;
                const char16_t* name;
                uint32_t place; // what tells where it is
            };
            for (const Kind& kind : { Kind{ "shafts of light of a lamp", u"Engine.PointLightComponent", 0x82447918 }, Kind{ "shafts of light of the sun", u"Engine.DirectionalLightComponent", 0x823BA1D8 } })
            {
                uint32_t good = 0, bad = 0, left = 0, drawn = 0;
                std::map<std::string, uint32_t> reasons;
                ScriptObject* light = nullptr;
                uint32_t guest = 0;
                for (ScriptObject* const one : m_live[m_program.Find(kind.name)])
                {
                    const auto at = m_to_guest.find(one);
                    if (at != m_to_guest.end() && Read32(at->second + 88) && one->type->id == m_program.Find(kind.name))
                        light = one, guest = at->second;
                }
                if (!light)
                    continue;
                const bool has_place = kind.place == 0x82447918;
                // All that is changed in it is put back afterwards
                const auto& names = { u"OcclusionDepthRange", u"BloomScale", u"BloomThreshold", u"BloomScreenBlendThreshold", u"RadialBlurPercent", u"OcclusionMaskDarkness" };
                std::vector<float> before;
                for (const char16_t* const name : names)
                    before.push_back(Native::Field<float>(m_machine, *light, name));
                const Native::Matrix there = Native::Field<Native::Matrix>(m_machine, *light, u"LightToWorld"), back = Native::Field<Native::Matrix>(m_machine, *light, u"WorldToLight");
                const bool shines = Native::Field<bool>(m_machine, *light, u"bRenderLightShafts");
                const char16_t* const length = has_place ? u"Radius" : u"TraceDistance";
                const float reach = Native::Field<float>(m_machine, *light, length);
                const Native::Members tint = Native::Inside(m_machine, *light, u"BloomTint");
                const std::array<uint8_t, 3> color{ tint.Get<uint8_t>(u"R"), tint.Get<uint8_t>(u"G"), tint.Get<uint8_t>(u"B") };
                for (uint32_t round = 0; round < 3000; round++)
                {
                    g_arena = kArena, g_watching = true;
                    const uint32_t known = Read32(guest + 88), scene = Allocate(16400), lights = Allocate(64), renderer = Allocate(512), view = Allocate(4176), frame = Allocate(64);
                    Native::Field<bool>(m_machine, *light, u"bRenderLightShafts") = true;
                    Write32(known + 340, Read32(known + 340) | 0x00040000);
                    const float values[6] = { any(4) ? between(1, 100000) : 20000, any(8) ? between(0, 20) : 0.0005f, between(0, 1), between(0, 10), between(0, 100), any(4) ? between(0, 1) : 1.0f };
                    size_t which = 0;
                    for (const char16_t* const name : names)
                        Native::Field<float>(m_machine, *light, name) = values[which++];
                    for (const auto& [to, value] : { std::pair(396u, 0), { 400u, 1 }, { 404u, 2 }, { 408u, 3 }, { 416u, 4 }, { 420u, 5 } })
                        put(guest + to, values[value]);
                    const uint32_t shade = numbers();
                    Write32(guest + 412, shade);
                    tint.Get<uint8_t>(u"R") = uint8_t(shade >> 16), tint.Get<uint8_t>(u"G") = uint8_t(shade >> 8), tint.Get<uint8_t>(u"B") = uint8_t(shade);
                    const Native::Vector eye{ between(-60000, 60000), between(-60000, 60000), between(-9000, 9000) };
                    const float far_away = has_place ? between(100, 4000) : between(1000, 200000);
                    Native::Field<float>(m_machine, *light, length) = far_away, put(has_place ? known + 784 : guest + 432, far_away);
                    Native::Matrix to_world = there, to_light = back;
                    if (has_place)
                        for (uint32_t i = 0; i < 3; i++)
                            put(guest + 208 + 4 * i, to_world.m[3][i] = (i ? i > 1 ? eye.z : eye.y : eye.x) + between(-4, 4) * far_away);
                    else
                    {
                        Native::Vector up{ between(-1, 1), between(-1, 1), between(-1, 1) };
                        up.Normalize();
                        put(guest + 104, to_light.m[0][2] = up.x), put(guest + 120, to_light.m[1][2] = up.y), put(guest + 136, to_light.m[2][2] = up.z);
                    }
                    Native::Field<Native::Matrix>(m_machine, *light, u"LightToWorld") = to_world, Native::Field<Native::Matrix>(m_machine, *light, u"WorldToLight") = to_light;
                    Write32(0x837A963C, 0); // what the picture is told is done at once
                    PPCContext& tells = NewContext();
                    tells.r3.u64 = guest, tells.r4.u64 = frame;
                    uint32_t code = RunOriginal(tells, PPC_LOOKUP_FUNC(GuestMemory::Base(), 0x823FB920));
                    PPCContext& places = NewContext();
                    places.r3.u64 = known + 192, places.r4.u64 = guest;
                    code = code ? code : RunOriginal(places, PPC_LOOKUP_FUNC(GuestMemory::Base(), kind.place));
                    // The eye
                    const Native::Rotator turn{ int32_t(any(65536)), int32_t(any(65536)), int32_t(any(65536)) };
                    Native::Matrix lens;
                    lens.m = { { { between(0.3f, 3), 0, 0, 0 }, { 0, between(0.3f, 5), 0, 0 }, { 0, 0, 0.999f, 1 }, { 0, 0, -9.99f, 0 } } };
                    const Native::Matrix onto_screen = Native::Matrix::FromRotationAndOrigin({}, { -eye.x, -eye.y, -eye.z }) * (Native::Matrix::FromRotationAndOrigin(turn, {}) * lens);
                    for (uint32_t i = 0; i < 16; i++)
                        put(view + 592 + 4 * i, onto_screen.m[i / 4][i % 4]), put(view + 512 + 4 * i, i % 5 ? 0.0f : 1.0f);
                    put(view + 784, eye.x), put(view + 788, eye.y), put(view + 792, eye.z), put(view + 1120, 10);
                    put(view + 1168, 0.5f), put(view + 1172, -0.5f), put(view + 1176, 0.5f), put(view + 1180, 0.5f);
                    put(view + 60, 1280), put(view + 64, 720), Write32(view + 76, 1280), Write32(view + 80, 720);
                    // What is drawn: lights and shadows, and the one light
                    Write32(renderer, scene), Write32(renderer + 24, 0), Write32(renderer + 28, 0x1020), Write32(renderer + 72, view), Write32(renderer + 76, 1);
                    Write32(lights, known), Write32(scene + 16292, lights), Write32(scene + 16296, 1), Write32(scene + 16300, 1), Write32(scene + 16304, 1), Write32(scene + 16324, 1), Write32(scene + 16328, 128);
                    ToldCard told;
                    g_told = &told;
                    PPCContext& draws = NewContext();
                    draws.r3.u64 = renderer;
                    code = code ? code : RunOriginal(draws, PPC_LOOKUP_FUNC(GuestMemory::Base(), 0x82821378));
                    g_told = nullptr, g_watching = false;
                    const std::optional<LightShafts> mine = Native::Scene::ShaftsOf(m_machine, *light, eye, onto_screen, 1280, 720);
                    PutBack();
                    if (code)
                    {
                        left++, reasons["the original did not end"]++;
                        continue;
                    }
                    std::string difference;
                    if (told.drawings.empty() == mine.has_value() || (mine && told.drawings.size() != 3))
                        difference = "drawn " + std::to_string(told.drawings.size()) + " times, natively " + (mine ? "3" : "0");
                    else if (mine)
                    {
                        drawn++;
                        using One = std::tuple<uint32_t, const float*, uint32_t>;
                        const float half_dots[8] = { 0, 0, 2 / 1280.0f, 0, 0, 2 / 720.0f, 2 / 1280.0f, 2 / 720.0f };
                        const std::vector<One> wanted[3] = {
                            has_place ? std::vector<One>{ { 48, mine->place.data(), 4 }, { 64, mine->eye.data(), 4 }, { 80, mine->inside.data(), 4 }, { 96, mine->how.data(), 4 }, { 112, mine->tint.data(), 4 }, { 128, &mine->faded, 1 }, { 144, half_dots, 8 } }
                                      : std::vector<One>{ { 48, mine->middle.data(), 2 }, { 64, mine->inside.data(), 4 }, { 80, mine->shape.data(), 4 }, { 96, mine->how.data(), 4 }, { 112, mine->tint.data(), 4 }, { 128, half_dots, 8 } },
                            { { 48, mine->middle.data(), 2 }, { 64, mine->inside.data(), 4 }, { 80, mine->shape.data(), 4 } },
                            { { 48, mine->middle.data(), 2 }, { 64, mine->shape.data(), 4 }, { 80, mine->how.data(), 4 }, { 96, mine->tint.data(), 4 }, { 128, &mine->least, 1 }, { 112, &mine->faded, 1 } },
                        };
                        for (size_t step = 0; step < 3; step++)
                            for (const auto& [place, from, count] : wanted[step])
                            {
                                const auto heard = std::ranges::find_if(told.drawings[step].values, [&](const auto& one) { return one.first == place; });
                                if (heard == told.drawings[step].values.end() || heard->second.size() < count)
                                {
                                    difference = difference.empty() ? "nothing told at " + std::to_string(place) + " in step " + std::to_string(step) : difference;
                                    continue;
                                }
                                for (uint32_t i = 0; i < count; i++)
                                    if (const float its = std::bit_cast<float>(heard->second[i]); its != from[i] && difference.empty())
                                        difference = std::format("step {}, at {}, number {}: {:.9g}, natively {:.9g}", step, place, i, its, from[i]);
                            }
                    }
                    good += difference.empty(), bad += !difference.empty();
                    if (!difference.empty() && bad <= m_show)
                        std::printf("%s: %s\n", kind.title, difference.c_str());
                }
                if (m_show)
                    std::printf("%s: %u drawn\n", kind.title, drawn);
                size_t which = 0;
                for (const char16_t* const name : names)
                    Native::Field<float>(m_machine, *light, name) = before[which++];
                Native::Field<Native::Matrix>(m_machine, *light, u"LightToWorld") = there, Native::Field<Native::Matrix>(m_machine, *light, u"WorldToLight") = back;
                Native::Field<bool>(m_machine, *light, u"bRenderLightShafts") = shines, Native::Field<float>(m_machine, *light, length) = reach;
                tint.Get<uint8_t>(u"R") = color[0], tint.Get<uint8_t>(u"G") = color[1], tint.Get<uint8_t>(u"B") = color[2];
                Report(kind.title, good, bad, left, reasons, functions, compared, untested, wrong, runs, abandoned, missing);
            }
        }
