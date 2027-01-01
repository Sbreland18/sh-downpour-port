// Part of ParityTest (script_test.cpp): the view of a lamp onto a thing that throws a shadow, and from a dot of the picture into the shadow's. Then those
// of a lamp onto everything that it reaches.

        void RunShadows(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            constexpr uint32_t kSpace = 0x824461F8, kBias = 0x82851088, kScreen = 0x828551A0;
            const char* const kTitle = "shadows of things near a lamp";
            uint32_t good = 0, bad = 0, left = 0;
            std::map<std::string, uint32_t> reasons;
            g_running = kTitle;
            std::vector<ScriptObject*> things;
            for (const auto& [object, address] : m_to_guest)
            {
                if (object->type && object->data && m_program.IsA(object->type->id, m_program.Find(u"Engine.PrimitiveComponent")))
                    things.push_back(const_cast<ScriptObject*>(object));
            }
            std::sort(things.begin(), things.end(), [](const auto* a, const auto* b) { return a->path < b->path; });
            const auto put = [](uint32_t at, float value) { Write32(at, std::bit_cast<uint32_t>(value)); };
            const auto put_matrix = [&](uint32_t at, const Native::Matrix& a) {
                for (uint32_t i = 0; i < 16; i++)
                    put(at + 4 * i, a.m[i / 4][i % 4]);
            };
            std::mt19937 numbers(5);
            const auto between = [&](float low, float high) { return std::uniform_real_distribution<float>(low, high)(numbers); };
            for (ScriptObject* const thing : things)
            {
                const Native::Members box = Native::Inside(m_machine, *thing, u"Bounds");
                Native::Scene::ShadowBounds of{ box.Get<Native::Vector>(u"Origin"), box.Get<Native::Vector>(u"BoxExtent"), box.Get<float>(u"SphereRadius") };
                if (of.radius <= 0)
                    continue;
                Native::Scene::ShadowLamp lamp;
                const float far_away = of.radius * between(0.0f, 8.0f);
                lamp.place = { of.middle.x + far_away * between(-1, 1), of.middle.y + far_away * between(-1, 1), of.middle.z + far_away * between(-1, 1) };
                lamp.reach = far_away * 2 + of.radius * between(2.0f, 12.0f);
                g_arena = kArena, g_watching = true;
                PPCContext& ctx = NewContext();
                const uint32_t light = Allocate(900), bounds = Allocate(32), space = Allocate(256), shadow = Allocate(1320), view = Allocate(4176), to = Allocate(64);
                put(light + 176, lamp.place.x), put(light + 180, lamp.place.y), put(light + 184, lamp.place.z), put(light + 784, lamp.reach), put(light + 800, lamp.farther);
                const float all[7] = { of.middle.x, of.middle.y, of.middle.z, of.half.x, of.half.y, of.half.z, of.radius };
                for (uint32_t i = 0; i < 7; i++)
                    put(bounds + 4 * i, all[i]);
                ctx.r3.u64 = light, ctx.r4.u64 = bounds, ctx.r5.u64 = space;
                uint32_t code = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), kSpace));
                const bool any = !code && ctx.r3.u32;
                const auto ours = Native::Scene::SpaceOfShadow(lamp, of);
                std::vector<std::pair<float, float>> values{ { float(any), float(ours.has_value()) } };
                const auto theirs = [](uint32_t at) { return std::bit_cast<float>(Read32(at)); };
                if (any && ours)
                {
                    values.push_back({ theirs(space), -ours->from.x }), values.push_back({ theirs(space + 4), -ours->from.y }), values.push_back({ theirs(space + 8), -ours->from.z });
                    for (uint32_t i = 0; i < 16; i++)
                        values.push_back({ theirs(space + 80 + 4 * i), ours->thrower.m[i / 4][i % 4] }), values.push_back({ theirs(space + 144 + 4 * i), ours->receiver.m[i / 4][i % 4] });
                    values.push_back({ theirs(space + 208), ours->depth }), values.push_back({ theirs(space + 216), ours->ratio });
                    // As a picture sees it
                    Native::Scene::ShadowSize size;
                    size.width = 1u << (4 + numbers() % 6), size.height = 1u << (4 + numbers() % 6);
                    const Native::Vector eye{ of.middle.x + between(-900, 900), of.middle.y + between(-900, 900), of.middle.z + between(-300, 300) };
                    Native::Matrix lens;
                    lens.m = { { { 1.3f, 0, 0, 0 }, { 0, 2.3f, 0, 0 }, { 0, 0, 0.999f, 1 }, { 0, 0, -9.99f, 0 } } };
                    const Native::Rotator turn{ int32_t(numbers() % 16384), int32_t(numbers() % 65536), 0 };
                    const Native::Matrix back = (Native::Matrix::FromRotationAndOrigin(turn, {}).Transposed() * lens).Inverse();
                    Write32(shadow, light), put(shadow + 96, -ours->from.x), put(shadow + 100, -ours->from.y), put(shadow + 104, -ours->from.z), put_matrix(shadow + 112, ours->thrower);
                    put(shadow + 304, ours->depth), Write32(shadow + 1212, size.width), Write32(shadow + 1216, size.height);
                    put_matrix(view + 512, back), put(view + 200, lens.m[2][2]), put(view + 216, lens.m[3][2]);
                    put(view + 576, -eye.x), put(view + 580, -eye.y), put(view + 584, -eye.z);
                    PPCContext& bias = NewContext();
                    bias.r3.u64 = shadow;
                    code = RunOriginal(bias, PPC_LOOKUP_FUNC(GuestMemory::Base(), kBias));
                    values.push_back({ float(bias.f1.f64), Native::Scene::ShadowBias(size) });
                    PPCContext& screen = NewContext();
                    screen.r3.u64 = to, screen.r4.u64 = shadow, screen.r5.u64 = view, screen.r6.u64 = 0;
                    code = code ? code : RunOriginal(screen, PPC_LOOKUP_FUNC(GuestMemory::Base(), kScreen));
                    const Native::Matrix whole = Native::Scene::FromScreenToShadow(*ours, size, lens, back, eye);
                    for (uint32_t i = 0; i < 16; i++)
                        values.push_back({ theirs(to + 4 * i), whole.m[i / 4][i % 4] });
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
                    std::printf("%s: value %zu is %.9g, natively %.9g\n", Plain(thing->path).c_str(), size_t(other - values.begin()), other->first, other->second);
            }
            Report(kTitle, good, bad, left, reasons, functions, compared, untested, wrong, runs, abandoned, missing);
        }

        void RunRoomShadows(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            constexpr uint32_t kCone = 0x82481B78, kAround = 0x82446F60, kBias = 0x82851088;
            const char* const kTitle = "shadows of a whole room";
            uint32_t good = 0, bad = 0, left = 0;
            std::map<std::string, uint32_t> reasons;
            g_running = kTitle;
            const auto put = [](uint32_t at, float value) { Write32(at, std::bit_cast<uint32_t>(value)); };
            const auto theirs = [](uint32_t at) { return std::bit_cast<float>(Read32(at)); };
            std::mt19937 numbers(7);
            const auto between = [&](float low, float high) { return std::uniform_real_distribution<float>(low, high)(numbers); };
            std::vector<ScriptObject*> lamps;
            for (const auto& [object, address] : m_to_guest)
            {
                if (object->type && object->data && m_program.IsA(object->type->id, m_program.Find(u"Engine.PointLightComponent")))
                    lamps.push_back(const_cast<ScriptObject*>(object));
            }
            std::sort(lamps.begin(), lamps.end(), [](const auto* a, const auto* b) { return a->path < b->path; });
            for (ScriptObject* const light : lamps)
            {
                // As it stands, and turned and moved
                for (const bool as_it_is : { true, false })
                {
                    Native::Scene::RoomLamp lamp;
                    lamp.to_lamp = Native::Field<Native::Matrix>(m_machine, *light, u"WorldToLight"), lamp.from_lamp = Native::Field<Native::Matrix>(m_machine, *light, u"LightToWorld");
                    lamp.reach = Native::Field<float>(m_machine, *light, u"Radius");
                    if (!as_it_is)
                    {
                        const Native::Rotator turn{ int32_t(numbers() % 65536), int32_t(numbers() % 65536), int32_t(numbers() % 65536) };
                        lamp.from_lamp = Native::Matrix::FromRotationAndOrigin(turn, { between(-9000, 9000), between(-9000, 9000), between(-900, 900) });
                        lamp.to_lamp = lamp.from_lamp.Inverse(), lamp.reach = between(50, 3000);
                    }
                    else if (lamp.from_lamp.m[3][3] != 1 || lamp.reach <= 0) // of a class default
                        continue;
                    const float edge = between(0.05f, 1.5f), steeper = 1 / float(Native::Tan(edge));
                    const int32_t dots = int32_t(16 + numbers() % 500);
                    std::vector<Native::Scene::ShadowSpace> ours{ Native::Scene::SpaceOfCone(lamp, edge) };
                    for (const Native::Scene::ShadowSpace& one : Native::Scene::SpacesAround(lamp, dots))
                        ours.push_back(one);

                    g_arena = kArena, g_watching = true;
                    PPCContext& ctx = NewContext();
                    const uint32_t scene = Allocate(3200), views = Allocate(16), view = Allocate(4176), cone = Allocate(1504), around = Allocate(1504), shadow = Allocate(1320);
                    for (uint32_t i = 0; i < 16; i++)
                        put(scene + 64 + 4 * i, lamp.to_lamp.m[i / 4][i % 4]), put(scene + 128 + 4 * i, lamp.from_lamp.m[i / 4][i % 4]);
                    put(scene + 784, lamp.reach), put(scene + 3152, steeper), Write32(scene + 352, uint32_t(dots)), Write32(views, view), Write32(views + 4, 1);
                    ctx.r3.u64 = scene, ctx.r4.u64 = views, ctx.r5.u64 = cone;
                    uint32_t code = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), kCone));
                    PPCContext& all = NewContext();
                    all.r3.u64 = scene, all.r4.u64 = views, all.r5.u64 = around;
                    code = code ? code : RunOriginal(all, PPC_LOOKUP_FUNC(GuestMemory::Base(), kAround));
                    std::vector<std::pair<float, float>> values{ { float(Read32(cone + 1456)), 1.0f }, { float(Read32(around + 1456)), 6.0f } };
                    for (uint32_t k = 0; !code && values[0].first == 1 && values[1].first == 6 && k < 7; k++)
                    {
                        const uint32_t at = k == 0 ? cone : around + (k - 1) * 240;
                        const Native::Scene::ShadowSpace& one = ours[k];
                        values.push_back({ theirs(at), -one.from.x }), values.push_back({ theirs(at + 4), -one.from.y }), values.push_back({ theirs(at + 8), -one.from.z });
                        for (uint32_t i = 0; i < 16; i++)
                            values.push_back({ theirs(at + 80 + 4 * i), one.thrower.m[i / 4][i % 4] }), values.push_back({ theirs(at + 144 + 4 * i), one.receiver.m[i / 4][i % 4] });
                        values.push_back({ theirs(at + 208), one.depth }), values.push_back({ theirs(at + 216), one.ratio }), values.push_back({ float(Read32(at + 228) >> 30 & 1), float(one.whole) });
                    }
                    Native::Scene::ShadowSize size;
                    size.width = 1u << (4 + numbers() % 6), size.height = 1u << (4 + numbers() % 6);
                    Write32(shadow, scene), Write32(shadow + 1212, size.width), Write32(shadow + 1216, size.height), Write32(shadow + 1224, 0xFFFFFFFF), Write32(shadow + 1228, 0x10000000);
                    PPCContext& bias = NewContext();
                    bias.r3.u64 = shadow;
                    code = code ? code : RunOriginal(bias, PPC_LOOKUP_FUNC(GuestMemory::Base(), kBias));
                    values.push_back({ float(bias.f1.f64), Native::Scene::ShadowBias(size, true) });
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
                        std::printf("%s: value %zu is %.9g, natively %.9g\n", Plain(light->path).c_str(), size_t(other - values.begin()), other->first, other->second);
                }
            }
            Report(kTitle, good, bad, left, reasons, functions, compared, untested, wrong, runs, abandoned, missing);
        }
