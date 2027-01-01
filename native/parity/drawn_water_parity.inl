// Part of ParityTest (script_test.cpp): surfaces of water as they are drawn.

        void RunDrawnWater(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            constexpr uint32_t kStrips = 0x828ECFD8, kHeights = 0x828ED8C0, kDivided = 0x828EF080, kRipples = 0x828F9D18;
            struct Count
            {
                const char* title;
                uint32_t good = 0, bad = 0, left = 0;
                std::map<std::string, uint32_t> reasons;
            } strips{ "strips of still water" }, heights{ "the picture of waves" }, divided{ "how water is divided" }, ripples{ "where fine ripples are" };
            const auto judge = [&](Count& count, uint32_t code, const auto& theirs, const auto& ours) {
                if (code)
                {
                    count.left++, count.reasons["the original did not end"]++;
                    return;
                }
                const bool same = theirs.size() == ours.size() && std::memcmp(theirs.data(), ours.data(), theirs.size() * sizeof(theirs[0])) == 0;
                (same ? count.good : count.bad)++;
                if (same || count.bad > m_show)
                    return;
                for (size_t i = 0; i < std::min(theirs.size(), ours.size()); i++)
                {
                    if (std::memcmp(&theirs[i], &ours[i], sizeof(theirs[0])) != 0)
                        return void(std::printf("%s: number %zu of %zu (%zu) is %s, natively %s\n", count.title, i, theirs.size(), ours.size(), std::to_string(theirs[i]).c_str(), std::to_string(ours[i]).c_str()));
                }
            };
            const auto real = [](uint32_t at) { return std::bit_cast<float>(Read32(at)); };
            std::mt19937 numbers(6);
            const auto whole = [&](uint32_t low, uint32_t high) { return low + numbers() % (high - low + 1); };
            const auto some = [&](float low, float high) { return low + (high - low) * float(numbers() % 65536) / 65536.0f; };
            const auto put = [](uint32_t at, float value) { Write32(at, std::bit_cast<uint32_t>(value)); };
            const auto usual = m_engine.waters;
            for (uint32_t round = 0; round < 60; round++)
            {
                for (ScriptObject* const o : m_live[m_program.Find(u"Engine.FluidSurfaceComponent")])
                {
                    const uint32_t guest = o && m_to_guest.contains(o) ? m_to_guest.at(o) : 0, at = guest ? Read32(guest + 700) : 0;
                    if (!at)
                        continue;
                    g_arena = kArena, g_watching = true;
                    Native::Scene::DrawnWater drawn;
                    float& finer = Native::Field<float>(m_machine, *o, u"GPUTessellationFactor");
                    const float finer_before = finer;
                    if (round > 0)
                    {
                        const uint32_t across = whole(1, 20) * 4 + 1, down = whole(1, 20) * 4 + 1, row = (across + 4) & ~3u, more_x = whole(0, 50), more_y = whole(0, 50);
                        Write32(at + 208, across), Write32(at + 212, down), Write32(at + 364, row), Write32(at + 316, across + more_x), Write32(at + 320, down + more_y);
                        Write32(at + 204, numbers() % 2);
                        for (uint32_t k = 0; k < 2; k++)
                            Write32(at + 300 + 8 * k, whole(0, more_x)), Write32(at + 304 + 8 * k, whole(0, more_y));
                        put(at + 224, some(1, 40)), put(at + 324, some(50, 3000)), put(at + 328, some(50, 3000));
                        Write32(at + 216, whole(1, 9)), Write32(at + 220, whole(1, 9)), Write32(at + 360, numbers() % 4 != 0), Write32(at + 284, numbers() % 4 != 0), Write32(at + 288, numbers() % 2);
                        for (uint32_t k = 0; k < 2; k++)
                        {
                            const uint32_t grid = (Allocate(row * (down + 2) * 4 + 32) + 15) & ~15u;
                            for (uint32_t i = 0; i < row * (down + 1); i++)
                                put(grid + i * 4, round % 5 ? some(-30, 30) : std::ldexp(some(-1, 1), int(numbers() % 40) - 20));
                            Write32(at + 192 + 4 * k, grid);
                        }
                        finer = std::array{ 1.0f, 2.0f, 3.0f, 4.0f, 7.0f, 16.0f, 0.5f }[numbers() % 7];
                        put(guest + 540, finer);
                        for (const uint32_t place : { 32u, 36u, 44u, 48u, 56u, 60u, 68u, 72u })
                            put(at + 3424 + place, some(-500, 500));
                        put(at + 3424 + 28, some(20, 1500));
                    }
                    // The original notes the place of the waves when it fills their picture, which is before it divides anything; here nothing may have been filled yet
                    const uint32_t shown = 3656 - 8 * Read32(at + 3644), begin = at + 300 + 8 * Read32(at + 204);
                    Write32(at + shown, Read32(begin)), Write32(at + shown + 4, Read32(begin + 4));
                    const Native::Water water = *WatersThere().at(o);
                    const int32_t coarse_x = int32_t(Read32(at + 216)), coarse_y = int32_t(Read32(at + 220)), way = int32_t(numbers() % 8);

                    const uint32_t count = uint32_t(4 * (coarse_x + 1) * (coarse_y + 1)), corners = Allocate(count * 20);
                    PPCContext& strip = NewContext();
                    strip.r3.u64 = at, strip.r4.u64 = corners;
                    uint32_t code = RunOriginal(strip, PPC_LOOKUP_FUNC(GuestMemory::Base(), kStrips));
                    std::vector<float> theirs, ours;
                    for (uint32_t i = 0; i < count * 5; i++)
                        theirs.push_back(real(corners + i * 4));
                    Native::Scene::StripsOfWater(water, coarse_x, coarse_y, drawn);
                    for (const Native::Scene::DrawnWater::Corner& one : drawn.corners)
                        ours.insert(ours.end(), { one.height, one.place[0], one.place[1], one.slope[0], one.slope[1] });
                    judge(strips, code, theirs, ours);

                    const uint32_t across = Read32(at + 208) + 1, down = Read32(at + 212) + 1, pitch = (across * 8 + 255) & ~255u, picture = Allocate(pitch * down + 512) + 15 & ~15u;
                    const uint32_t texture = Allocate(48), d3d = Allocate(64), now = Read32(at + 3644);
                    for (uint32_t i = 0; i < pitch * down; i += 4)
                        Write32(picture + i, 0);
                    Write32(texture + 28, 2), Write32(texture + 8, d3d); // a picture that the processor may write to, and that is open already
                    Write32(at + 384 + 4 * now, texture), Write32(at + 392, picture), Write32(at + 396, pitch), Write32(at + 512, Allocate(count * 20)), Write32(at + 3140 + 52 * now, 0);
                    PPCContext& wave = NewContext();
                    wave.r3.u64 = at;
                    code = RunOriginal(wave, PPC_LOOKUP_FUNC(GuestMemory::Base(), kHeights));
                    std::vector<uint16_t> high, high_ours;
                    for (uint32_t y = 0; y < down; y++)
                    {
                        for (uint32_t x = 0; x < across * 4; x++)
                            high.push_back(GuestMemory::Read16(picture + y * pitch + x * 2));
                    }
                    Native::Scene::HeightsOfWater(water, drawn);
                    for (const std::array<uint16_t, 4>& one : drawn.heights)
                        high_ours.insert(high_ours.end(), one.begin(), one.end());
                    judge(heights, code, high, high_ours);
                    Write32(at + 3644, now);

                    PPCContext& divide = NewContext();
                    divide.r3.u64 = at, divide.r4.u64 = uint32_t(way);
                    code = RunOriginal(divide, PPC_LOOKUP_FUNC(GuestMemory::Base(), kDivided));
                    Native::Scene::DivideWater(m_machine, *o, water, way, drawn);
                    theirs.clear(), ours.clear();
                    for (const auto& [place, value] : { std::pair(336u, &drawn.grid), { 416u, &drawn.division }, { 432u, &drawn.first }, { 448u, &drawn.second }, { 464u, &drawn.on_heights } })
                    {
                        for (uint32_t i = 0; i < 4; i++)
                            theirs.push_back(real(at + place + i * 4)), ours.push_back((*value)[i]);
                    }
                    theirs.insert(theirs.end(), { real(at + 408), float(int32_t(Read32(at + 400))), float(int32_t(Read32(at + 404))), float(Read32(at + 480)) });
                    ours.insert(ours.end(), { drawn.pieces, float(drawn.patches[0]), float(drawn.patches[1]), drawn.other_way ? 1.0f : 0.0f });
                    for (std::vector<float>* const all : { &theirs, &ours })
                    {
                        for (float& v : *all)
                            v = v == 0 ? 0 : v; // a zero's sign does not matter to a shader
                    }
                    judge(divided, code, theirs, ours);

                    const uint32_t fine = Allocate(256);
                    PPCContext& ripple = NewContext();
                    ripple.r3.u64 = fine, ripple.r4.u64 = 0, ripple.r5.u64 = at;
                    Write32(at + 3600, 0);
                    code = RunOriginal(ripple, PPC_LOOKUP_FUNC(GuestMemory::Base(), kRipples));
                    Native::Scene::PlaceFineRipples(water, drawn);
                    theirs.clear(), ours.clear();
                    for (uint32_t i = 0; i < 4; i++)
                        theirs.push_back(real(fine + 156 + i * 4)), ours.push_back(drawn.fine_start[i]);
                    for (uint32_t i = 0; i < 4; i++)
                        theirs.push_back(real(fine + 172 + i * 4)), ours.push_back(drawn.fine_size[i]);
                    judge(ripples, code, theirs, ours);

                    finer = finer_before;
                    g_watching = false;
                    PutBack();
                }
            }
            m_engine.waters = usual;
            for (Count* const count : { &strips, &heights, &divided, &ripples })
            {
                if (count->good + count->bad + count->left > 0) // a saved state can be without water
                    Report(count->title, count->good, count->bad, count->left, count->reasons, functions, compared, untested, wrong, runs, abandoned, missing);
            }
        }
