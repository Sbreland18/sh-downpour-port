// Part of ParityTest (script_test.cpp): the corners and triangles of ground as it is drawn, and which coverings lie on a part of it.

        void RunDrawnGround(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            constexpr uint32_t kCorners = 0x8291C880, kTriangles = 0x82922C38, kCount = 0x82922A40, kCovered = 0x8291DDF8, kHeights = 468, kPlaces = 480;
            struct Count
            {
                const char* title;
                uint32_t good = 0, bad = 0, left = 0;
                std::map<std::string, uint32_t> reasons;
            } corners{ "corners of ground" }, triangles{ "triangles of ground" }, covered{ "coverings of a part of ground" };
            const auto judge = [&](Count& count, uint32_t code, auto& theirs, auto& ours) {
                if (code)
                {
                    count.left++, count.reasons["the original did not end"]++;
                    return;
                }
                std::ranges::sort(theirs), std::ranges::sort(ours);
                (theirs == ours ? count.good : count.bad)++;
                if (theirs != ours && count.bad <= m_show)
                    std::printf("%s: %zu of the original's, %zu natively, different\n", count.title, theirs.size(), ours.size());
            };
            const auto byte = [](uint32_t at) { return uint32_t(GuestMemory::Base()[at]); };
            std::mt19937 numbers(5);
            std::vector<const Native::ScriptObject*> all;
            for (const auto& [component, part] : m_engine.ground_parts)
                all.push_back(component);
            std::ranges::sort(all, {}, [&](const Native::ScriptObject* one) { return m_to_guest.at(one); });
            for (uint32_t round = 0; round < 12; round++)
            {
                for (const Native::ScriptObject* const one : all)
                {
                    Native::ScriptObject& component = const_cast<Native::ScriptObject&>(*one);
                    Native::GroundPart part = m_engine.ground_parts.at(one);
                    if (!part.ground)
                        continue;
                    Native::Ground ground = *part.ground;
                    part.ground = &ground;
                    const uint32_t guest = m_to_guest.at(one), actor = Read32(guest + 40);
                    g_arena = kArena, g_watching = true;
                    if (round > 0) // other heights, holes and cuts than it has
                    {
                        for (size_t i = 0; i < ground.heights.size(); i++)
                        {
                            ground.heights[i] = uint16_t(round % 3 ? 32768 + int32_t(numbers() % 4000) - 2000 : numbers());
                            ground.places[i] = uint8_t((numbers() % 4 == 0) | (numbers() % 2) << 1);
                            GuestMemory::Write16(Read32(actor + kHeights) + uint32_t(i) * 2, ground.heights[i]), GuestMemory::Write8(Read32(actor + kPlaces) + uint32_t(i), ground.places[i]);
                        }
                    }
                    if (const int32_t other = 1 << round % 5; round > 1 && Read32(guest + 524) % uint32_t(other) == 0 && Read32(guest + 528) % uint32_t(other) == 0) // more or fewer squares together
                    {
                        ground.detail = other, Write32(actor + 576, uint32_t(other));
                        Write32(guest + 516, Read32(guest + 524) / uint32_t(other)), Write32(guest + 520, Read32(guest + 528) / uint32_t(other));
                    }
                    const uint32_t finest = uint32_t(ground.detail), across = Read32(guest + 516), down = Read32(guest + 520);
                    const uint32_t shape = Allocate(160), levels = Allocate((across + 2) * (down + 2)), buffer = Allocate(80), resource = Allocate(32), d3d = Allocate(32), its = Allocate(4);
                    for (uint32_t i = 0; i < (across + 2) * (down + 2); i++)
                        GuestMemory::Write8(levels + i, uint8_t(finest));
                    const std::pair<uint32_t, uint32_t> about[] = { { 16, guest }, { 20, across }, { 24, down }, { 28, Read32(guest + 508) }, { 32, Read32(guest + 512) }, { 36, Read32(guest + 524) }, { 40, Read32(guest + 528) }, { 52, finest }, { 56, 1 }, { 100, levels } };
                    for (const auto& [at, value] : about)
                        Write32(shape + at, value);
                    Write32(guest + 76, actor), Write32(its, actor), Write32(resource + 8, d3d);

                    const bool melts = round % 2;
                    const uint32_t each = melts ? 12 : 8;
                    Native::ScriptObject& its_actor = *m_machine.Use(Native::Field<Native::ScriptObject*>(m_machine, component, u"Outer"));
                    const bool usual = Native::Field<bool>(m_machine, its_actor, u"bMorphingEnabled");
                    Native::Field<bool>(m_machine, its_actor, u"bMorphingEnabled") = melts;
                    const uint32_t width = Read32(guest + 524), height = Read32(guest + 528), count = (width + 1) * (height + 1);
                    const uint32_t corners_at = Allocate(count * each);
                    Write32(d3d + 20, 0xFFFFFFFF), Write32(d3d + 24, corners_at), Write32(d3d + 28, count * each); // a buffer of the graphics card that lies here
                    Write32(buffer + 20, resource), Write32(buffer + 28, shape), Write32(buffer + 32, guest), GuestMemory::Write8(buffer + 56, melts);
                    PPCContext& fill = NewContext();
                    fill.r3.u64 = buffer, fill.r4.u64 = finest;
                    uint32_t code = RunOriginal(fill, PPC_LOOKUP_FUNC(GuestMemory::Base(), kCorners));
                    const uint32_t order = Allocate(80);
                    Write32(order + 20, resource), Write32(order + 24, its), Write32(order + 28, shape), Write32(order + 32, finest), Write32(order + 36, finest), Write32(order + 56, finest * finest), Write32(order + 60, across * finest * finest + finest);
                    PPCContext& counting = NewContext();
                    counting.r3.u64 = order;
                    uint32_t order_code = RunOriginal(counting, PPC_LOOKUP_FUNC(GuestMemory::Base(), kCount));
                    const uint32_t how_many = counting.r3.u32;
                    const uint32_t order_at = Allocate(how_many * 6 + 4);
                    Write32(d3d + 24, order_at), Write32(d3d + 28, how_many * 6);
                    Write32(order + 40, how_many);
                    PPCContext& list = NewContext();
                    list.r3.u64 = order;
                    order_code = order_code ? order_code : RunOriginal(list, PPC_LOOKUP_FUNC(GuestMemory::Base(), kTriangles));
                    PPCContext& covers = NewContext();
                    covers.r3.u64 = guest;
                    const uint32_t covers_code = RunOriginal(covers, PPC_LOOKUP_FUNC(GuestMemory::Base(), kCovered));

                    const Native::Scene::DrawnGround drawn = Native::Scene::GroundToDraw(m_machine, component, part);
                    Native::Field<bool>(m_machine, its_actor, u"bMorphingEnabled") = usual;
                    std::vector<std::array<float, 9>> theirs, ours;
                    for (uint32_t i = 0; i < count; i++)
                    {
                        const uint32_t at = corners_at + i * each, steep = Read32(at + 4);
                        theirs.push_back({ float(byte(at + 3)), float(byte(at + 2)), float(byte(at + 1)), float(byte(at)), float(int16_t(steep >> 16)), float(int16_t(steep)) });
                        if (melts)
                            theirs.back()[6] = float(byte(at + 11)), theirs.back()[7] = float(byte(at + 9)), theirs.back()[8] = float(byte(at + 8));
                    }
                    for (size_t i = 0; i < drawn.places.size(); i++)
                    {
                        ours.push_back({ drawn.places[i][0], drawn.places[i][1], drawn.places[i][2], drawn.places[i][3], drawn.slopes[i][0], drawn.slopes[i][1] });
                        if (melts)
                            ours.back()[6] = drawn.coarser.at(i)[0], ours.back()[7] = drawn.coarser[i][2], ours.back()[8] = drawn.coarser[i][3];
                    }
                    // A triangle by where its corners are, from whichever of them comes first
                    using Triangle = std::array<std::pair<uint32_t, uint32_t>, 3>;
                    std::vector<Triangle> their_order, our_order;
                    const auto turned = [](Triangle one) {
                        std::ranges::rotate(one, std::ranges::min_element(one));
                        return one;
                    };
                    for (uint32_t i = 0; i < how_many; i++)
                    {
                        Triangle a;
                        for (uint32_t k = 0; k < 3; k++)
                        {
                            const uint32_t at = corners_at + GuestMemory::Read16(order_at + i * 6 + k * 2) * each;
                            a[k] = { byte(at + 3), byte(at + 2) };
                        }
                        their_order.push_back(turned(a));
                    }
                    for (size_t i = 0; i + 2 < drawn.order.size(); i += 3)
                    {
                        Triangle a;
                        for (size_t k = 0; k < 3; k++)
                            a[k] = { uint32_t(drawn.places[drawn.order[i + k]][0]), uint32_t(drawn.places[drawn.order[i + k]][1]) };
                        our_order.push_back(turned(a));
                    }
                    judge(corners, code, theirs, ours);
                    judge(triangles, code ? code : order_code, their_order, our_order);
                    const uint32_t mask = covers_code ? 0 : Read32(guest + 548) + Read32(guest + 560) * 12;
                    std::vector<uint64_t> their_mask{ covers_code ? 0 : uint64_t(Read32(mask)) << 32 | Read32(mask + 4) }, our_mask{ drawn.covered };
                    judge(covered, covers_code, their_mask, our_mask);
                    g_watching = false;
                    PutBack();
                }
            }
            for (Count* const count : { &corners, &triangles, &covered })
            {
                if (count->good + count->bad + count->left > 0) // a saved state can be without ground
                    Report(count->title, count->good, count->bad, count->left, count->reasons, functions, compared, untested, wrong, runs, abandoned, missing);
            }
        }
