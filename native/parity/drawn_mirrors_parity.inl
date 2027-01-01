// Part of ParityTest (script_test.cpp): mirrors. When the scene is drawn for one, from where, and how the lens leaves out what is behind the glass.

        void RunDrawnMirrors(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            const auto put = [](uint32_t at, float value) { Write32(at, std::bit_cast<uint32_t>(value)); };
            const auto get = [](uint32_t at) { return std::bit_cast<float>(Read32(at)); };
            std::mt19937 numbers(29);
            const auto between = [&](float low, float high) { return std::uniform_real_distribution<float>(low, high)(numbers); };
            const auto any = [&](uint32_t several) { return uint32_t(numbers() % several); };
            using Values = std::vector<std::pair<float, float>>;
            const auto compare = [&](const char* title, const std::function<uint32_t(Values&)>& one) {
                uint32_t good = 0, bad = 0, left = 0;
                std::map<std::string, uint32_t> reasons;
                for (uint32_t round = 0; round < 3000; round++)
                {
                    Values values;
                    g_arena = kArena, g_watching = true;
                    const uint32_t code = one(values);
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
                        std::printf("%s: value %zu is %.9g, natively %.9g\n", title, size_t(other - values.begin()), other->first, other->second);
                }
                Report(title, good, bad, left, reasons, functions, compared, untested, wrong, runs, abandoned, missing);
            };
            ScriptObject* const world = m_live[m_program.Find(u"Engine.WorldInfo")].front();
            ScriptObject& mirror = *m_machine.MakeObject(m_program.Find(u"Engine.SceneCaptureReflectComponent"), world, {}, nullptr);
            ScriptObject& owner = *m_machine.MakeObject(m_program.Find(u"Engine.SceneCaptureReflectActor"), world, {}, nullptr);
            compare("when a mirror is drawn, what is drawn in it and where its glass is", [&](Values& values) {
                const uint32_t guest = Allocate(256), of = Allocate(512), table = Allocate(512), family = Allocate(64), views = Allocate(16), view = Allocate(4176);
                Write32(guest, table), Write32(table + 344, 0x826B2D38);
                const bool owned = any(8) != 0;
                Write32(guest + 76, owned ? of : 0), Native::Field<ScriptObject*>(m_machine, mirror, u"Owner") = owned ? &owner : nullptr;
                const Native::Vector at{ between(-60000, 60000), between(-60000, 60000), between(-9000, 9000) };
                const Native::Rotator turn = any(3) ? Native::Rotator{ int32_t(any(65536)), int32_t(any(65536)), int32_t(any(65536)) } : Native::Rotator{ 16384, 0, 0 };
                Native::Field<Native::Vector>(m_machine, owner, u"Location") = at, Native::Field<Native::Rotator>(m_machine, owner, u"Rotation") = turn;
                put(of + 84, at.x), put(of + 88, at.y), put(of + 92, at.z), Write32(of + 96, uint32_t(turn.pitch)), Write32(of + 100, uint32_t(turn.yaw)), Write32(of + 104, uint32_t(turn.roll));
                uint32_t flags = 0;
                for (const auto& [name, bit, chance] : { std::tuple(u"bEnabled", 0x80000000u, 8u), std::tuple(u"bEnablePostProcess", 0x40000000u, 2u), std::tuple(u"bEnableFog", 0x20000000u, 2u),
                                                         std::tuple(u"bSkipUpdateIfOwnerOccluded", 0x04000000u, 2u) })
                {
                    const bool is = any(chance) != 0;
                    Native::Field<bool>(m_machine, mirror, name) = is, flags |= is ? bit : 0;
                }
                Write32(guest + 88, flags);
                const uint8_t mode = uint8_t(any(4));
                Native::Field<uint8_t>(m_machine, mirror, u"ViewMode") = mode, GuestMemory::Write8(guest + 96, mode);
                const float often = any(4) ? between(0, 100) : 1000.0f, reach = any(4) ? between(0, 3000) : 0.0f;
                Native::Field<float>(m_machine, mirror, u"FrameRate") = often, put(guest + 104, often);
                Native::Field<float>(m_machine, mirror, u"MaxUpdateDist") = reach, put(guest + 112, reach);
                PPCContext& makes = NewContext();
                makes.r3.u64 = guest;
                uint32_t code = RunOriginal(makes, PPC_LOOKUP_FUNC(GuestMemory::Base(), 0x826B5840));
                const uint32_t made = makes.r3.u32;
                if (code || !made)
                    return code ? code : 1;
                const Native::Scene::Color flat = Native::Scene::FlatOf(m_machine, mirror);
                for (uint32_t i = 0; i < 4; i++)
                    values.push_back({ get(made + 112 + 4 * i), flat[i] });
                const Native::Scene::Shown shown = Native::Scene::ShownIn(m_machine, mirror);
                const uint32_t high = Read32(made + 8), low = Read32(made + 12);
                values.push_back({ float((low & 0x1000) != 0), float(shown.lights) }), values.push_back({ float((high & 0x800) != 0), float(shown.fog) });
                values.push_back({ float((low & 0x40) != 0), float(shown.effects) });
                if (shown.lights)
                    values.push_back({ float((low & 0x20) != 0), float(shown.shadows) });
                const float now = between(0, 100), last = any(4) ? now - between(-0.1f, 0.3f) : 0.0f, seen = now - between(0, 2);
                const Native::Vector eye{ at.x + between(-1500, 1500), at.y + between(-1500, 1500), at.z + between(-500, 500) };
                put(made + 68, last), put(of + 248, seen), Native::Field<float>(m_machine, owner, u"LastRenderTime") = seen;
                Write32(family, views), Write32(family + 4, 1), put(family + 28, now), Write32(views, view);
                put(view + 784, eye.x), put(view + 788, eye.y), put(view + 792, eye.z);
                PPCContext& asks = NewContext();
                asks.r3.u64 = made, asks.r4.u64 = family;
                code = RunOriginal(asks, PPC_LOOKUP_FUNC(GuestMemory::Base(), 0x826B2F30));
                // The original compares with 0 where a capture is not enabled; the native one is never asked then
                if (flags & 0x80000000)
                    values.push_back({ float(asks.r3.u32 & 0xFF), float(Native::Scene::IsDue(m_machine, mirror, last, now, eye)) });
                return code;
            });
            compare("the lens of a mirror, which leaves out what is behind the glass", [&](Values& values) {
                const uint32_t matrix = Allocate(64), turned = Allocate(64), plane = Allocate(16), there = Allocate(16), lens = Allocate(64), out = Allocate(64);
                const auto write = [&](uint32_t to, const Native::Matrix& from) {
                    for (uint32_t i = 0; i < 16; i++)
                        put(to + 4 * i, from.m[i / 4][i % 4]);
                };
                Native::Matrix from_world = Native::Matrix::FromRotationAndOrigin({ int32_t(any(65536)), int32_t(any(65536)), int32_t(any(65536)) }, { between(-9000, 9000), between(-9000, 9000), between(-9000, 9000) });
                if (any(2))
                    for (size_t i = 0; i < 3; i++)
                        from_world.m[i][0] *= -1;
                write(matrix, from_world);
                Native::Vector up{ between(-1, 1), between(-1, 1), between(-1, 1) };
                up.Normalize();
                const Native::Scene::Color flat{ up.x, up.y, up.z, between(-9000, 9000) };
                for (uint32_t i = 0; i < 4; i++)
                    put(plane + 4 * i, flat[i]);
                PPCContext& beside = NewContext();
                beside.r3.u64 = turned, beside.r4.u64 = matrix;
                uint32_t code = RunOriginal(beside, PPC_LOOKUP_FUNC(GuestMemory::Base(), 0x823D2450));
                PPCContext& size = NewContext();
                size.r3.u64 = matrix;
                code = code ? code : RunOriginal(size, PPC_LOOKUP_FUNC(GuestMemory::Base(), 0x823D4798));
                const double determinant = size.f1.f64;
                PPCContext& moves = NewContext();
                moves.r3.u64 = there, moves.r4.u64 = plane, moves.r5.u64 = matrix, moves.r7.u64 = turned, moves.f1.f64 = determinant;
                code = code ? code : RunOriginal(moves, PPC_LOOKUP_FUNC(GuestMemory::Base(), 0x823D2530));
                const Native::Scene::Color mine = Native::Scene::FlatInView(flat, from_world);
                for (uint32_t i = 0; i < 4; i++)
                    values.push_back({ get(there + 4 * i), mine[i] });
                Native::Matrix usual;
                usual.m = { { { between(0.3f, 3), 0, 0, 0 }, { 0, between(0.3f, 5), 0, 0 }, { 0, 0, any(2) ? 0.999f : between(1, 1.1f), 1 }, { 0, 0, between(-20, -1), 0 } } };
                write(lens, usual);
                PPCContext& cuts = NewContext();
                cuts.r3.u64 = out, cuts.r4.u64 = lens, cuts.r5.u64 = there;
                code = code ? code : RunOriginal(cuts, PPC_LOOKUP_FUNC(GuestMemory::Base(), 0x826BBD88));
                const Native::Matrix cut = Native::Scene::LensFrom(usual, mine);
                for (uint32_t i = 0; i < 16; i++)
                    values.push_back({ get(out + 4 * i), cut.m[i / 4][i % 4] });
                return code;
            });
            ForgetNewObjects();
        }
