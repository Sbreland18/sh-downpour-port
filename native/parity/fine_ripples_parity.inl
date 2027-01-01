// Part of ParityTest (script_test.cpp): what the graphics card is told to do for the fine ripples of water.

        void RunFineRipples(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            constexpr uint32_t kMove = 0x828F67C0, kPictures = 80, kSurfaces = 92;
            uint32_t good = 0, bad = 0, left = 0;
            std::map<std::string, uint32_t> reasons;
            std::mt19937 numbers(7);
            const auto whole = [&](uint32_t low, uint32_t high) { return low + numbers() % (high - low + 1); };
            const auto some = [&](float low, float high) { return low + (high - low) * float(numbers() % 65536) / 65536.0f; };
            const auto put = [](uint32_t at, float value) { Write32(at, std::bit_cast<uint32_t>(value)); };
            const auto real = [](uint32_t at) { return std::bit_cast<float>(Read32(at)); };
            using Numbers = std::vector<float>; // one drawing: its kind, its values, its pictures and where it goes
            for (uint32_t round = 0; round < 400; round++)
            {
                g_arena = kArena, g_watching = true;
                const uint32_t at = Allocate(256), pushes = Allocate(12), list = Allocate(24 * 8);
                Native::Water water;
                Native::Scene::RipplesSoFar so_far;
                const float rate = some(10, 60), seconds = round % 9 == 0 ? some(0.3f, 1) : round % 4 == 0 ? some(0, 0.01f) : some(0, 0.1f);
                const Native::Scene::RippleSettings settings{ rate, some(0, 40), some(0, 1), some(0, 2), some(0.1f, 4) };
                water.ripple_points = int32_t(16u << whole(0, 5)), water.ripples_size = some(50, 2000), water.ripples = water.ripples_begun = true;
                water.ripples_near = { some(-900, 900), some(-900, 900) };
                so_far.now = int32_t(whole(0, 2)), so_far.left_over = some(0, 1 / rate);
                Write32(at + 20, uint32_t(so_far.now)), Write32(at + 24, uint32_t(water.ripple_points)), put(at + 28, water.ripples_size), Write32(at + 208, 1), put(at + 216, so_far.left_over);
                for (uint32_t i = 0; i < 2; i++)
                    put(at + 32 + 4 * i, water.ripples_near[i]);
                for (uint32_t k = 0; k < 3; k++)
                {
                    Write32(at + kPictures + 4 * k, 0x1000 + k); // nobody looks into them
                    for (uint32_t i = 0; i < 2; i++)
                        so_far.at[k][i] = water.ripples_near[i] + some(-20, 20), put(at + 44 + 12 * k + 4 * i, so_far.at[k][i]);
                }
                std::vector<Native::Water::Push>& all = water.pushes[0];
                for (uint32_t i = 0; i < whole(0, 4); i++)
                {
                    const float half = water.ripples_size * 0.7f;
                    all.push_back({ { water.ripples_near[0] + some(-half, half), water.ripples_near[1] + some(-half, half), some(-5, 5) }, some(-20, 20), some(1, water.ripples_size * 0.3f), numbers() % 2 == 0 });
                }
                for (uint32_t i = 0; i < uint32_t(all.size()); i++)
                {
                    const uint32_t to = list + 24 * i;
                    put(to, all[i].place.x), put(to + 4, all[i].place.y), put(to + 8, all[i].place.z), put(to + 12, all[i].strength), put(to + 16, all[i].radius), Write32(to + 20, all[i].once);
                }
                Write32(pushes, list), Write32(pushes + 4, uint32_t(all.size())), Write32(pushes + 8, 8);

                PPCContext& ctx = NewContext();
                ctx.r3.u64 = at, ctx.r5.u64 = pushes;
                ctx.f1.f64 = seconds, ctx.f2.f64 = settings.rate, ctx.f3.f64 = settings.damping, ctx.f4.f64 = settings.speed, ctx.f5.f64 = settings.transfer, ctx.f6.f64 = settings.scale;
                ToldCard told;
                g_told = &told;
                const uint32_t code = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), kMove));
                g_told = nullptr;
                std::vector<Numbers> theirs, ours;
                for (const ToldCard::Drawing& one : told.drawings)
                {
                    if (one.values.empty())
                        continue; // a copy of the picture that is drawn into next, which has to be in the card's own memory first
                    Numbers& n = theirs.emplace_back();
                    for (const auto& [place, values] : one.values)
                    {
                        n.push_back(float(place));
                        for (const uint32_t v : values)
                            n.push_back(std::bit_cast<float>(v));
                    }
                    for (const auto& [place, picture] : one.pictures)
                        n.push_back(float(place)), n.push_back(float(picture) - 0x1000);
                    n.insert(n.end(), one.rectangle.begin(), one.rectangle.begin() + 4);
                    n.push_back(one.into >= at + kSurfaces ? float((one.into - at - kSurfaces) / 28) : -1);
                }
                theirs.push_back({ float(Read32(at + 20)), real(at + 216), real(at + 44), real(at + 48), real(at + 56), real(at + 60), real(at + 68), real(at + 72) });
                const std::vector<Native::Scene::RippleStep> steps = Native::Scene::StepRipples(settings, water, so_far, seconds);
                for (const Native::Scene::RippleStep& s : steps)
                {
                    using Step = Native::Scene::RippleStep;
                    const float cell = 1.0f / float(s.points);
                    Numbers n;
                    if (s.kind == Step::Push)
                        n = { 48, s.place[0], s.place[1], 64, s.radius, 80, s.strength, 0, float(s.from) };
                    else if (s.kind == Step::Spread)
                        n = { 48, cell, cell, 64, s.keeps, 80, s.speed, 96, s.moved[0], s.moved[1], 112, s.moved_older[0], s.moved_older[1], 0, float(s.from), 1, float(s.older) };
                    else
                        n = { 48, cell, cell, 64, s.scale, 80, 0.3f, 0, float(s.from) };
                    n.insert(n.end(), s.within.begin(), s.within.end());
                    n.push_back(s.kind == Step::Steepness ? 3.0f : float(s.into)); // where the last picture comes after the three
                    ours.push_back(std::move(n));
                }
                ours.push_back({ float(so_far.now), so_far.left_over, so_far.at[0][0], so_far.at[0][1], so_far.at[1][0], so_far.at[1][1], so_far.at[2][0], so_far.at[2][1] });
                const bool same = theirs == ours;
                if (code)
                    left++, reasons["the original did not end"]++;
                else
                    (same ? good : bad)++;
                if (!code && !same && bad <= m_show)
                {
                    std::printf("fine ripples, round %u: %zu drawings, natively %zu\n", round, theirs.size(), ours.size());
                    for (size_t i = 0; i < std::min(theirs.size(), ours.size()); i++)
                    {
                        if (theirs[i] == ours[i])
                            continue;
                        for (const auto& [who, n] : { std::pair("original", &theirs[i]), { "natively", &ours[i] } })
                        {
                            std::printf("  %zu %s:", i, who);
                            for (const float v : *n)
                                std::printf(" %.9g", v);
                            std::printf("\n");
                        }
                        break;
                    }
                }
                g_watching = false;
                PutBack();
            }
            Report("fine ripples of water", good, bad, left, reasons, functions, compared, untested, wrong, runs, abandoned, missing);
        }
