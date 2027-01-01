// Part of ParityTest (script_test.cpp): the glow of lamps as it is drawn. How much a lamp looks to the eye, and the squares of its glow.

        void RunDrawnFlares(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            constexpr uint32_t kMaterials = 0x828E67E8, kRead = 0x828E78B0, kCone = 0x828E9500, kLamp = 0x828E7C48, kReflections = 0x828E80C8, kNothing = 0x82A0BD40;
            constexpr uint32_t kNumbers = 19; // of a corner. Nothing uses the last one
            struct Count
            {
                const char* title;
                uint32_t good = 0, bad = 0, left = 0;
                std::map<std::string, uint32_t> reasons;
            } cones{ "how much a lamp looks to the eye" }, squares{ "the squares of a lamp's glow" };
            const auto judge = [&](Count& count, uint32_t code, const std::vector<std::pair<float, float>>& values) {
                if (code)
                {
                    count.left++, count.reasons["the original did not end"]++;
                    return;
                }
                const auto other = std::ranges::find_if(values, [](const auto& both) { return both.first != both.second && !(std::isnan(both.first) && std::isnan(both.second)); });
                count.good += other == values.end(), count.bad += other != values.end();
                if (other != values.end() && count.bad <= m_show)
                    std::printf("%s: value %zu of %zu is %.9g, natively %.9g\n", count.title, size_t(other - values.begin()), values.size(), other->first, other->second);
            };
            const auto put = [](uint32_t at, float value) { Write32(at, std::bit_cast<uint32_t>(value)); };
            const auto get = [](uint32_t at) { return std::bit_cast<float>(Read32(at)); };
            const auto put_matrix = [&](uint32_t at, const Native::Matrix& a) {
                for (uint32_t i = 0; i < 16; i++)
                    put(at + 4 * i, a.m[i / 4][i % 4]);
            };
            std::mt19937 numbers(17);
            const auto between = [&](float low, float high) { return std::uniform_real_distribution<float>(low, high)(numbers); };
            const auto turned = [&] { return Native::Rotator{ int32_t(numbers() % 65536), int32_t(numbers() % 65536), int32_t(numbers() % 65536) }; };
            const auto& patterns = m_live[m_program.Find(u"Engine.LensFlare")];
            for (ScriptObject* const flare : m_live[m_program.Find(u"Engine.LensFlareComponent")])
            {
                const uint32_t guest = flare && m_to_guest.contains(flare) ? m_to_guest.at(flare) : 0;
                if (!guest || !Native::Field<ScriptObject*>(m_machine, *flare, u"Template"))
                    continue;
                auto& pattern = Native::Field<ScriptObject*>(m_machine, *flare, u"Template");
                auto& stands = Native::Field<Native::Matrix>(m_machine, *flare, u"LocalToWorld");
                auto& source = Native::Field<Native::Scene::Color>(m_machine, *flare, u"SourceColor");
                float* const cone[4] = { &Native::Field<float>(m_machine, *flare, u"OuterCone"), &Native::Field<float>(m_machine, *flare, u"InnerCone"), &Native::Field<float>(m_machine, *flare, u"ConeFudgeFactor"),
                                         &Native::Field<float>(m_machine, *flare, u"Radius") };
                ScriptObject* const its_pattern = pattern;
                const Native::Matrix its_place = stands;
                auto& shown = Native::Field<Native::ScriptArray>(m_machine, *flare, u"Materials");
                const Native::ScriptArray its_materials = std::exchange(shown, {});
                const Native::Scene::Color its_color = source;
                const float its_cone[4] = { *cone[0], *cone[1], *cone[2], *cone[3] };
                for (ScriptObject* const other : patterns)
                {
                    if (!other || !m_to_guest.contains(other) || other->path.find(u"Default__") != other->path.npos)
                        continue;
                    pattern = other;
                    Native::FillFlare(m_machine, *flare, true);
                    for (uint32_t round = 0; round < 1500; round++)
                    {
                        g_arena = kArena, g_watching = true;
                        // The lamp, and an eye that mostly looks about there
                        const Native::Vector at{ between(-5000, 5000), between(-5000, 5000), between(-5000, 5000) };
                        stands = Native::Matrix::FromRotationAndOrigin(turned(), at);
                        for (size_t i = 0; i < 3; i++)
                            for (size_t k = 0; k < 3; k++)
                                stands.m[i][k] *= round % 3 ? 1.0f : 1.7f;
                        const Native::Vector x{ stands.m[0][0], stands.m[0][1], stands.m[0][2] };
                        const float away = between(5, 900), aside = round % 4 ? away * 0.6f : away * 3;
                        const Native::Vector eye{ at.x + x.x * away + between(-aside, aside), at.y + x.y * away + between(-aside, aside), at.z + x.z * away + between(-aside, aside) };
                        Native::Vector z{ at.x - eye.x + between(-aside, aside) * 0.5f, at.y - eye.y + between(-aside, aside) * 0.5f, at.z - eye.z + between(-aside, aside) * 0.5f };
                        z.Normalize();
                        Native::Vector right{ -z.y, z.x, 0 };
                        right.Normalize();
                        const Native::Vector up{ z.y * right.z - z.z * right.y, z.z * right.x - z.x * right.z, z.x * right.y - z.y * right.x };
                        Native::Matrix look, lens;
                        look.m = { { { right.x, up.x, z.x, 0 }, { right.y, up.y, z.y, 0 }, { right.z, up.z, z.z, 0 }, { 0, 0, 0, 1 } } };
                        for (size_t k = 0; k < 3; k++)
                            look.m[3][k] = -(eye.x * look.m[0][k] + eye.y * look.m[1][k] + eye.z * look.m[2][k]);
                        lens.m = { { { between(0.8f, 1.6f), 0, 0, 0 }, { 0, between(1.4f, 2.5f), 0, 0 }, { 0, 0, 1.0001f, 1 }, { 0, 0, -10, 0 } } };
                        const Native::Matrix axes = look.Inverse(), onto_screen = look * lens, back = onto_screen.Inverse();
                        const Native::Scene::FlareEye seen{ onto_screen, back, eye, { axes.m[2][0], axes.m[2][1], axes.m[2][2] } };
                        *cone[0] = round % 7 ? between(0, 100) : 0.0f, *cone[1] = between(-10, 60), *cone[2] = between(0.5f, 1.5f), *cone[3] = round % 3 ? 0.0f : between(50, 2000);
                        source = { between(0, 2), between(0, 2), between(0, 2), between(0, 1) };

                        const uint32_t view = Allocate(4176), proxy = Allocate(400), data = Allocate(360), draws = Allocate(4), table = Allocate(64);
                        put_matrix(view + 96, look), put_matrix(view + 592, onto_screen), put_matrix(view + 720, back);
                        put(view + 784, eye.x), put(view + 788, eye.y), put(view + 792, eye.z);
                        put_matrix(proxy + 32, stands), put(proxy + 96, 1);
                        for (uint32_t i = 0; i < 4; i++)
                            put(proxy + 280 + 4 * i, *cone[i]), put(proxy + 304 + 4 * i, source[i]);
                        put(proxy + 296, 1);
                        PPCContext& looks = NewContext();
                        looks.r3.u64 = proxy, looks.r4.u64 = view;
                        uint32_t code = RunOriginal(looks, PPC_LOOKUP_FUNC(GuestMemory::Base(), kCone));
                        const auto strength = Native::Scene::StrengthOfFlare(m_machine, *flare, seen);
                        judge(cones, code, { { float(looks.r3.u32 != 0), float(strength.has_value()) }, { strength ? get(proxy + 296) : 0.0f, strength.value_or(0) } });

                        // The same pattern, sometimes with other ways to count
                        Write32(guest + 480, m_to_guest.at(other));
                        Write32(draws, table);
                        for (uint32_t i = 0; i < 16; i++)
                            Write32(table + 4 * i, kNothing);
                        PPCContext& materials = NewContext();
                        materials.r3.u64 = guest, materials.r4.u64 = 1;
                        code = code ? code : RunOriginal(materials, PPC_LOOKUP_FUNC(GuestMemory::Base(), kMaterials));
                        PPCContext& read = NewContext();
                        read.r3.u64 = data, read.r4.u64 = guest;
                        code = code ? code : RunOriginal(read, PPC_LOOKUP_FUNC(GuestMemory::Base(), kRead));
                        if (code)
                        {
                            squares.left++, squares.reasons["the original could not read the pattern"]++;
                            g_watching = false, PutBack();
                            continue;
                        }
                        const Native::ScriptArray& all = Native::Field<Native::ScriptArray>(m_machine, *other, u"Reflections");
                        struct Ways
                        {
                            bool *by_lamp, *evenly, *of_source;
                            bool before[3];
                        };
                        std::vector<Ways> ways;
                        for (int32_t i = -1; i < all.count; i++)
                        {
                            const Native::Members its = i < 0 ? Native::Inside(m_machine, *other, u"SourceElement") : Native::InList(m_machine, *other, u"Reflections", all, i);
                            Ways& way = ways.emplace_back(Ways{ &its.Get<bool>(u"bUseSourceDistance"), &its.Get<bool>(u"bNormalizeRadialDistance"), &its.Get<bool>(u"bModulateColorBySource"), {} });
                            way.before[0] = *way.by_lamp, way.before[1] = *way.evenly, way.before[2] = *way.of_source;
                            if (round % 2 == 0)
                                continue;
                            const uint32_t flags = (i < 0 ? data + 4 : Read32(data + 328) + uint32_t(i) * 324) + 4, set = numbers() % 8;
                            *way.by_lamp = set & 1, *way.evenly = set & 2, *way.of_source = set & 4;
                            Write32(flags, (Read32(flags) & 0x8FFFFFFF) | (set & 1 ? 0x40000000 : 0) | (set & 2 ? 0x20000000 : 0) | (set & 4 ? 0x10000000 : 0));
                        }
                        m_engine.light_seed = Read32(kLightSeed);
                        for (const uint32_t which : { kLamp, kReflections })
                        {
                            PPCContext& draw = NewContext();
                            draw.r3.u64 = data, draw.r4.u64 = proxy, draw.r5.u64 = draws, draw.r6.u64 = view, draw.r7.u64 = 1;
                            code = code ? code : RunOriginal(draw, PPC_LOOKUP_FUNC(GuestMemory::Base(), which));
                        }
                        std::vector<std::pair<float, float>> values;
                        const auto ours = Native::Scene::SquaresOfFlare(m_machine, m_engine, *flare, seen, get(proxy + 296));
                        std::vector<uint32_t> order;
                        for (const bool lamp : { true, false })
                            for (uint32_t i = 0; i < Read32(data + 352); i++)
                                if (const int32_t which = int32_t(Read32(Read32(data + 348) + 8 * i)); (which < 0) == lamp)
                                    order.push_back(uint32_t(which + 1));
                        values.push_back({ float(order.size()), float(ours.size()) });
                        for (size_t i = 0; i < std::min(order.size(), ours.size()); i++)
                            for (uint32_t corner = 0; corner < 4; corner++)
                            {
                                const auto here = std::bit_cast<std::array<float, 20>>(ours[i].corners[corner]);
                                for (uint32_t k = 0; k < kNumbers; k++)
                                    values.push_back({ get(Read32(data + 344) + order[i] * 320 + corner * 80 + 4 * k), here[k] });
                            }
                        values.push_back({ float(Read32(kLightSeed) == m_engine.light_seed), 1.0f });
                        judge(squares, code, values);
                        for (const Ways& way : ways)
                            *way.by_lamp = way.before[0], *way.evenly = way.before[1], *way.of_source = way.before[2];
                        g_watching = false;
                        PutBack();
                    }
                }
                pattern = its_pattern, stands = its_place, source = its_color;
                for (size_t i = 0; i < 4; i++)
                    *cone[i] = its_cone[i];
                shown = its_materials;
            }
            for (Count* const count : { &cones, &squares })
                Report(count->title, count->good, count->bad, count->left, count->reasons, functions, compared, untested, wrong, runs, abandoned, missing);
        }
