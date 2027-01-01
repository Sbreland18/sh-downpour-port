// Part of ParityTest (script_test.cpp): particles as they are drawn. Their order from far to near, their corners, and how they stand when they are locked to an axis.

        void RunDrawnParticles(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            constexpr uint32_t kSort = 0x828C5C40, kCorners = 0x828C62E8, kCornersOfParts = 0x828C7308, kLock = 0x828DA628, kNothing = 0x82A0BD40, kMeshes = 0x828C8C90, kNone = 0x82882AD0, kDraw = 0x828CB7E0;
            constexpr uint32_t kSize = 320, kCircle = 120, kImages = 200, kParameters = 240; // of a particle
            const auto put = [](uint32_t at, float value) { Write32(at, std::bit_cast<uint32_t>(value)); };
            const auto get = [](uint32_t at) { return std::bit_cast<float>(Read32(at)); };
            const auto put_vector = [&](uint32_t at, const Native::Vector& v) { put(at, v.x), put(at + 4, v.y), put(at + 8, v.z); };
            std::mt19937 numbers(7);
            const auto between = [&](float low, float high) { return std::uniform_real_distribution<float>(low, high)(numbers); };
            const auto anywhere = [&](float far_away) { return Native::Vector{ between(-far_away, far_away), between(-far_away, far_away), between(-far_away, far_away) }; };
            struct Count
            {
                const char* title;
                uint32_t good = 0, bad = 0, left = 0;
                std::map<std::string, uint32_t> reasons;
            } sorted{ "order of particles" }, corners{ "corners of particles" }, parts{ "corners of particles with parts of pictures" }, locked{ "particles locked to an axis" }, meshes{ "particles that are meshes" };
            static std::vector<float> theirs_drawn;
            PPCFunc* const usual_draw = PPC_LOOKUP_FUNC(GuestMemory::Base(), kDraw);
            const auto judge = [&](Count& count, uint32_t code, const std::vector<std::pair<float, float>>& values) {
                if (code)
                {
                    count.left++, count.reasons["the original did not end"]++;
                    return;
                }
                const auto other = std::ranges::find_if(values, [](const auto& both) { return both.first != both.second; });
                count.good += other == values.end(), count.bad += other != values.end();
                if (other != values.end() && count.bad <= m_show)
                    std::printf("%s: value %zu of %zu is %.9g, natively %.9g\n", count.title, size_t(other - values.begin()), values.size(), other->first, other->second);
            };
            for (uint32_t round = 0; round < 400; round++)
            {
                Native::Matrix place = Native::Matrix::FromRotationAndOrigin({ int32_t(numbers() % 65536), int32_t(numbers() % 65536), int32_t(numbers() % 65536) }, anywhere(5000));
                for (size_t i = 0; i < 3; i++)
                    for (size_t k = 0; k < 3; k++)
                        place.m[i][k] *= round % 3 ? 1.0f : 1.7f;
                std::vector<Native::Particle> particles(1 + numbers() % 30);
                for (Native::Particle& p : particles)
                {
                    p.old_place = anywhere(900), p.age = between(0, 1), p.place = anywhere(900), p.turned = between(-7, 7), p.size = anywhere(50);
                    p.colour = { between(0, 2), between(0, 2), between(0, 2), between(0, 1) };
                    p.parameters = { between(-3, 3), between(-3, 3), between(-3, 3), between(-3, 3) };
                    p.images.across = between(0, 4), p.images.down = between(0, 4), p.images.next_across = between(0, 4), p.images.next_down = between(0, 4), p.images.blend = between(0, 1);
                    p.orbits.resize(1), p.orbits[0].offset = anywhere(30), p.orbits[0].before = anywhere(30);
                }
                const uint32_t count = uint32_t(particles.size());
                const bool own = numbers() % 2;
                g_arena = kArena, g_watching = true;
                const uint32_t all = Allocate(count * kSize), indices = Allocate(64), data = Allocate(200), proxy = Allocate(128);
                for (uint32_t i = 0; i < 16; i++)
                    put(proxy + 32 + 4 * i, place.m[i / 4][i % 4]);
                for (uint32_t i = 0; i < count; i++)
                {
                    const Native::Particle& p = particles[i];
                    const uint32_t at = all + i * kSize;
                    put_vector(at, p.old_place), put(at + 12, p.age), put_vector(at + 16, p.place), put(at + 44, p.turned), put_vector(at + 80, p.size);
                    put_vector(at + kCircle + 12, p.orbits[0].offset), put_vector(at + kCircle + 60, p.orbits[0].before);
                    for (uint32_t k = 0; k < 4; k++)
                        put(at + 96 + 4 * k, p.colour[k]), put(at + kParameters + 4 * k, p.parameters[k]);
                    const float images[5] = { p.images.across, p.images.down, p.images.blend, p.images.next_across, p.images.next_down };
                    for (uint32_t k = 0; k < 5; k++)
                        put(at + kImages + 4 + 4 * k, images[k]);
                }
                for (uint32_t i = 0; i < 32; i += 2)
                    Write32(indices + 2 * i, i << 16 | (i + 1));

                // Who looks
                const Native::Matrix view_axes = Native::Matrix::FromRotationAndOrigin({ int32_t(numbers() % 16384), int32_t(numbers() % 65536), 0 }, {});
                const Native::Scene::ParticleEye eye{ anywhere(4000), { view_axes.m[0][0], view_axes.m[0][1], view_axes.m[0][2] } };
                const uint32_t view = Allocate(900), list = Allocate(16), keys = Allocate(count * 8), pointers = Allocate(16);
                put(view + 592 + 8, eye.ahead.x), put(view + 592 + 24, eye.ahead.y), put(view + 592 + 40, eye.ahead.z);
                put(view + 592 + 56, -(eye.ahead.x * eye.place.x + eye.ahead.y * eye.place.y + eye.ahead.z * eye.place.z)), put_vector(view + 784, eye.place);
                Write32(list, keys), Write32(list + 8, count), Write32(pointers, all), Write32(pointers + 4, indices);
                const int32_t mode = int32_t(1 + round % 4);
                PPCContext& sort = NewContext();
                sort.r3.u64 = uint64_t(mode), sort.r4.u64 = own, sort.r5.u64 = count, sort.r6.u64 = pointers, sort.r7.u64 = kSize, sort.r8.u64 = pointers + 4, sort.r9.u64 = view, sort.r10.u64 = proxy + 32;
                Write32(sort.r1.u32 + 84, list);
                uint32_t code = RunOriginal(sort, PPC_LOOKUP_FUNC(GuestMemory::Base(), kSort));
                const std::vector<uint16_t> order = Native::Scene::OrderOfParticles(particles, mode, own ? &place : nullptr, eye);
                std::vector<std::pair<float, float>> values;
                for (uint32_t i = 0; i < count; i++)
                    values.push_back({ float(Read32(keys + 8 * i)), float(order[i]) });
                judge(sorted, code, values);

                // Their corners, in the order that the original found
                const uint32_t more = Allocate(64), corners_at = Allocate(count * 4 * 104), order_at = Allocate(count * 12);
                const bool circles = numbers() % 2, has_parameters = numbers() % 2, in_order = numbers() % 2, in_parts = round % 2;
                const Native::Scene::ParticleLook look{ anywhere(3), uint8_t(numbers() % 4), own, place, circles ? 0 : -1, in_parts, int32_t(1 + numbers() % 5), int32_t(1 + numbers() % 5), has_parameters };
                Write32(data + 12, proxy), Write32(data + 24, has_parameters ? more : 0), Write32(data + 48, count), Write32(data + 52, kSize), Write32(data + 56, all), Write32(data + 68, indices);
                put_vector(data + 80, look.scale), Write32(data + 96, uint32_t(look.shape) << 24), Write32(data + 100, own), Write32(data + 120, circles ? kCircle : 0);
                const int32_t most = round % 5 ? -1 : int32_t(numbers() % 30);
                Write32(data + 112, uint32_t(most)), Write32(data + 124, has_parameters ? kParameters : 0), Write32(data + 164, kImages), Write32(data + 168, uint32_t(look.across)), Write32(data + 172, uint32_t(look.down));
                PPCContext& fill = NewContext();
                fill.r3.u64 = data, fill.r4.u64 = corners_at, fill.r5.u64 = order_at, fill.r6.u64 = in_order ? list : 0;
                code = code ? code : RunOriginal(fill, PPC_LOOKUP_FUNC(GuestMemory::Base(), in_parts ? kCornersOfParts : kCorners));
                std::vector<uint16_t> as_drawn(most >= 0 ? std::min(count, uint32_t(most)) : count);
                for (uint32_t i = 0; i < as_drawn.size(); i++)
                    as_drawn[i] = in_order ? uint16_t(Read32(keys + 8 * i)) : uint16_t(i);
                const auto ours = Native::Scene::CornersOfParticles(particles, as_drawn, look);
                values.clear();
                const uint32_t each = (in_parts ? 88u : 64u) + (has_parameters ? 16u : 0u);
                for (uint32_t i = 0; i < ours.size(); i++)
                {
                    const auto here = std::bit_cast<std::array<float, 26>>(ours[i]);
                    for (uint32_t k = 0; k < (in_parts ? 22u : 16u); k++)
                        values.push_back({ get(corners_at + i * each + 4 * k), here[k] });
                    for (uint32_t k = 0; has_parameters && k < 4; k++)
                        values.push_back({ get(corners_at + i * each + each - 16 + 4 * k), ours[i].parameters[k] });
                }
                for (uint32_t i = 0; i < count; i++) // where they circled is remembered
                {
                    const Native::Vector& before = particles[i].orbits[0].before;
                    const uint32_t at = all + i * kSize + kCircle + 60;
                    values.push_back({ get(at), before.x }), values.push_back({ get(at + 4), before.y }), values.push_back({ get(at + 8), before.z });
                }
                judge(in_parts ? parts : corners, code, values);

                // Locked to an axis
                const uint32_t stand_at = Allocate(80), table = Allocate(32), up = Allocate(16), right = Allocate(16);
                Native::Scene::ParticleStand stand;
                stand.lock = uint8_t(1 + numbers() % 9);
                Write32(stand_at, table), Write32(table + 20, kNothing), Write32(stand_at + 60, own), Write32(stand_at + 68, uint32_t(stand.lock) << 24);
                PPCContext& lock = NewContext();
                lock.r3.u64 = proxy, lock.r4.u64 = stand_at, lock.r5.u64 = own, lock.r6.u64 = up, lock.r7.u64 = right;
                code = RunOriginal(lock, PPC_LOOKUP_FUNC(GuestMemory::Base(), kLock));
                Native::Matrix as_it_is{};
                for (size_t i = 0; i < 4; i++)
                    for (size_t k = 0; k < 4; k++)
                        as_it_is.m[i][k] = i == k;
                Native::Scene::LockParticles(stand, own ? place : as_it_is, own);
                values = { { get(up), stand.up.x }, { get(up + 4), stand.up.y }, { get(up + 8), stand.up.z }, { get(right), stand.right.x }, { get(right + 4), stand.right.y }, { get(right + 8), stand.right.z } };
                judge(locked, code, values);

                // Meshes. What the original would draw is written down here
                constexpr uint32_t kTurns = 260;
                const uint32_t pictures = Allocate(304), eyes = Allocate(64), form = Allocate(64), levels = Allocate(4), level = Allocate(400), part = Allocate(64), worn = Allocate(172), family = Allocate(64), thing = Allocate(200), around = Allocate(128);
                Native::Scene::MeshParticleLook mesh;
                static_cast<Native::Scene::ParticleLook&>(mesh) = look;
                mesh.turns = numbers() % 2, mesh.scaled_picture = numbers() % 2, mesh.parts_of_picture = numbers() % 2;
                for (uint32_t i = 0; i < count; i++)
                {
                    particles[i].mesh_turned = anywhere(400);
                    put_vector(all + i * kSize + kTurns, particles[i].mesh_turned);
                    if (i % 7 == 3)
                        put(all + i * kSize + 12, particles[i].age = 1);
                }
                Write32(pictures + 4, 0x40000000), Write32(pictures + 12, proxy), Write32(pictures + 48, count), Write32(pictures + 52, kSize), Write32(pictures + 56, all), Write32(pictures + 68, indices);
                put_vector(pictures + 80, mesh.scale), Write32(pictures + 96, uint32_t(mesh.shape) << 24), Write32(pictures + 100, own), Write32(pictures + 112, uint32_t(most));
                Write32(pictures + 120, circles ? kCircle : 0), Write32(pictures + 124, has_parameters ? kParameters : 0), Write32(pictures + 164, mesh.parts_of_picture), Write32(pictures + 168, kImages);
                Write32(pictures + 172, uint32_t(mesh.across)), Write32(pictures + 176, uint32_t(mesh.down)), Write32(pictures + 180, mesh.scaled_picture), Write32(pictures + 184, kTurns), Write32(pictures + 192, mesh.turns);
                Write32(pictures + 212, form), Write32(pictures + 248, worn), Write32(pictures + 252, 1);
                Write32(form + 60, levels), Write32(levels, level), Write32(level + 220, part), Write32(level + 224, 1), Write32(part + 32, 3), Write32(worn + 88, form), Write32(view, family);
                Write32(thing + 16, around), put(thing + 96, 1);
                for (uint32_t i = 0; i < 16; i++)
                    put(thing + 32 + 4 * i, place.m[i / 4][i % 4]);
                Write32(eyes, eyes + 4), Write32(eyes + 4 + 24, kNone), Write32(eyes + 4 + 28, kDraw), Write32(eyes + 4 + 32, kNone);
                theirs_drawn.clear();
                PPC_LOOKUP_FUNC(GuestMemory::Base(), kDraw) = [](PPCContext& ctx, uint8_t*) {
                    const uint32_t batch = ctx.r4.u32, its = Read32(batch + 20);
                    for (uint32_t i = 0; i < 16; i++)
                        theirs_drawn.push_back(std::bit_cast<float>(Read32(batch + 48 + 4 * i)));
                    for (uint32_t i = 0; i < 20; i++)
                        theirs_drawn.push_back(std::bit_cast<float>(Read32(its + 92 + 4 * i)));
                };
                PPCContext& draws = NewContext();
                draws.r3.u64 = pictures, draws.r4.u64 = thing, draws.r5.u64 = eyes, draws.r6.u64 = view, draws.r7.u64 = 0;
                code = RunOriginal(draws, PPC_LOOKUP_FUNC(GuestMemory::Base(), kMeshes));
                PPC_LOOKUP_FUNC(GuestMemory::Base(), kDraw) = usual_draw;
                const std::vector<Native::Scene::MeshParticle> placed = Native::Scene::PlacesOfMeshes(particles, as_drawn.size(), mesh, eye.place);
                values = { { float(theirs_drawn.size()), float(placed.size() * 36) } };
                for (size_t i = 0; i < placed.size() && theirs_drawn.size() == placed.size() * 36; i++)
                {
                    for (size_t k = 0; k < 16; k++)
                        values.push_back({ theirs_drawn[i * 36 + k], placed[i].place.m[k / 4][k % 4] });
                    size_t at = i * 36 + 16;
                    for (const Native::Scene::Color& color : { placed[i].color, placed[i].part, placed[i].next_part, placed[i].part_size, placed[i].parameters })
                        for (const float value : color)
                            values.push_back({ theirs_drawn[at++], value });
                }
                judge(meshes, code, values);
                g_watching = false;
                PutBack();
            }
            for (Count* const count : { &sorted, &corners, &parts, &locked, &meshes })
                Report(count->title, count->good, count->bad, count->left, count->reasons, functions, compared, untested, wrong, runs, abandoned, missing);
        }
