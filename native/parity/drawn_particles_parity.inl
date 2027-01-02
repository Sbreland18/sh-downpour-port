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

        // Beams and trails as they are drawn: the corners of all their strips
        void RunDrawnBeams(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            constexpr uint32_t kStill = 0x828CE680, kTrembling = 0x828CF480, kCount = 0x82893C80, kTrail = 0x828D71D0;
            constexpr uint32_t kHead = 320, kCorner = 72, kMostCorners = 4000, kUnset = 0x7FC12345;
            const auto put = [](uint32_t at, float value) { Write32(at, std::bit_cast<uint32_t>(value)); };
            const auto get = [](uint32_t at) { return std::bit_cast<float>(Read32(at)); };
            const auto put_vector = [&](uint32_t at, const Native::Vector& v) { put(at, v.x), put(at + 4, v.y), put(at + 8, v.z); };
            std::mt19937 numbers(11);
            const auto between = [&](float low, float high) { return std::uniform_real_distribution<float>(low, high)(numbers); };
            const auto anywhere = [&](float far_away) { return Native::Vector{ between(-far_away, far_away), between(-far_away, far_away), between(-far_away, far_away) }; };
            struct Count
            {
                const char* title;
                uint32_t good = 0, bad = 0, left = 0;
                std::map<std::string, uint32_t> reasons;
            } still{ "corners of straight and bent beams" }, trembling{ "corners of beams that tremble" }, bent{ "corners of bent beams that tremble" }, counted{ "how many places a trail has" }, trail{ "corners of trails" };
            using Values = std::vector<std::pair<uint32_t, uint32_t>>;
            const auto both = [](Values& values, uint32_t a, float b) { values.push_back({ a, std::bit_cast<uint32_t>(b) }); };
            const auto judge = [&](Count& count, uint32_t code, const Values& values) {
                if (code)
                {
                    count.left++, count.reasons["the original did not end"]++;
                    return;
                }
                const auto same = [](const auto& v) { return v.first == v.second || ((v.first | v.second) << 1) == 0 || (std::isnan(std::bit_cast<float>(v.first)) && std::isnan(std::bit_cast<float>(v.second))); };
                const auto other = std::ranges::find_if_not(values, same);
                count.good += other == values.end(), count.bad += other != values.end();
                if (other != values.end() && count.bad <= m_show)
                    std::printf("%s: value %zu of %zu is %.9g, natively %.9g\n", count.title, size_t(other - values.begin()), values.size(), std::bit_cast<float>(other->first), std::bit_cast<float>(other->second));
            };
            const auto put_particle = [&](uint32_t at, const Native::Particle& p) {
                put_vector(at, p.old_place), put(at + 12, p.age), put_vector(at + 16, p.place), put(at + 44, p.turned), put_vector(at + 80, p.size);
                for (uint32_t k = 0; k < 4; k++)
                    put(at + 96 + 4 * k, p.colour[k]), put(at + 240 + 4 * k, p.parameters[k]);
            };
            const auto any_particle = [&] {
                Native::Particle p;
                p.old_place = anywhere(900), p.age = between(0, 1), p.place = anywhere(900), p.turned = between(-7, 7), p.size = anywhere(50);
                p.colour = { between(0, 2), between(0, 2), between(0, 2), between(0, 1) };
                p.parameters = { between(-3, 3), between(-3, 3), between(-3, 3), between(-3, 3) };
                return p;
            };
            // Every number of a corner that the original writes
            const auto corners = [&](Values& values, uint32_t at, const Native::Scene::Strips& strips, uint32_t size, bool tiles) {
                for (const Native::Scene::ParticleCorner& c : strips.corners)
                {
                    const auto here = std::bit_cast<std::array<float, 26>>(c);
                    for (uint32_t k = 0; k < (tiles ? 18u : 16u); k++)
                        both(values, Read32(at + 4 * k), here[k]);
                    for (uint32_t k = 0; size > kCorner && k < 4; k++)
                        both(values, Read32(at + kCorner + 4 * k), c.parameters[k]);
                    at += size;
                }
                values.push_back({ Read32(at), kUnset }); // and no more of them
            };

            for (uint32_t round = 0; round < 900; round++)
            {
                Native::Matrix place = Native::Matrix::FromRotationAndOrigin({ int32_t(numbers() % 65536), int32_t(numbers() % 65536), int32_t(numbers() % 65536) }, anywhere(5000));
                const Native::Vector eye = anywhere(4000);
                Native::Scene::BeamLook look;
                look.width = between(0.5f, 3), look.place = place, look.sheets = int32_t(numbers() % 4), look.up_step = int32_t(numbers() % 2);
                look.tile_distance = numbers() % 2 ? between(20, 200) : 0.0f, look.tapers = numbers() % 2, look.trembles = round % 3 != 0;
                look.points = round % 3 == 1 ? 0 : int32_t(numbers() % 12);
                if (!look.trembles && look.points > 1)
                    look.up_step = 0;
                look.source_known = numbers() % 2, look.target_known = numbers() % 2, look.glides = numbers() % 2, look.end_trembles = numbers() % 2, look.scales = numbers() % 2;
                look.frequency = int32_t(1 + numbers() % 10), look.sections = int32_t(1 + numbers() % 6), look.range = between(0, 2), look.strength = between(0, 60), look.tension = between(-1, 1);
                look.speed = anywhere(50), look.lock_time = numbers() % 4 ? between(0, 1) : -1.0f, look.lock_radius = between(0, 8);

                const uint32_t points = uint32_t(look.points), room = uint32_t(look.frequency + 1), sections = uint32_t(look.sections);
                const uint32_t tapers = look.trembles ? (room + 1) * sections : points > 0 ? points + 1 : 2;
                const uint32_t noise_at = 96 + 12 * points, next_at = noise_at + 8 + 12 * room, scale_at = next_at + (look.glides ? 12 * room : 0), taper_at = scale_at + (look.scales ? 4 : 0);
                const uint32_t size = kHead + taper_at + 4 * tapers;
                std::vector<Native::Particle> particles(1 + numbers() % 4);
                for (Native::Particle& p : particles)
                {
                    p = any_particle();
                    Native::ParticleBeam& b = p.beam.emplace();
                    b.source = anywhere(900), b.source_way = anywhere(1), b.source_strength = between(0, 90), b.target = anywhere(900), b.target_way = anywhere(1), b.target_strength = between(0, 90);
                    b.way = b.target + Native::Vector{ -b.source.x, -b.source.y, -b.source.z };
                    const float length = std::sqrt(b.way.x * b.way.x + b.way.y * b.way.y + b.way.z * b.way.z);
                    b.way = { b.way.x / length, b.way.y / length, b.way.z / length };
                    b.arrived = numbers() % 2, b.bends = look.points, b.part = numbers() % 2 ? between(0, 1) : 0.0f;
                    b.steps = look.trembles ? int32_t(numbers() % room) : int32_t(numbers() % (points + 1));
                    b.step = length / float(b.steps + 1), b.triangles = &p == &particles[0] || numbers() % 8 ? 2 : 0; // the first finds the side for all: without it the original uses what its memory happens to hold
                    for (uint32_t i = 0; i < points; i++)
                        b.points.push_back(anywhere(900));
                    b.noise_time = between(0, 1), b.noise_step = between(0, 0.1f), b.noise_scale = between(0, 2);
                    for (uint32_t i = 0; look.trembles && i < room; i++)
                    {
                        b.noise.push_back(anywhere(40));
                        if (look.glides)
                            b.next_noise.push_back(anywhere(40));
                    }
                    for (uint32_t i = 0; look.tapers && i < tapers; i++)
                        b.taper.push_back(between(0, 2));
                }

                const uint32_t count = uint32_t(particles.size());
                g_arena = kArena, g_watching = true;
                const uint32_t all = Allocate(count * size), indices = Allocate(64), data = Allocate(360), proxy = Allocate(128), view = Allocate(900), corners_at = Allocate(kMostCorners * kCorner);
                for (uint32_t i = 0; i < 32; i += 2)
                    Write32(indices + 2 * i, i << 16 | (i + 1));
                for (uint32_t i = 0; i < kMostCorners; i++)
                    Write32(corners_at + i * kCorner, kUnset);
                for (uint32_t i = 0; i < 16; i++)
                    put(proxy + 32 + 4 * i, place.m[i / 4][i % 4]), put(view + 96 + 4 * i, i % 5 == 0 ? 1.0f : 0.0f);
                put_vector(view + 96 + 48, { -eye.x, -eye.y, -eye.z });
                for (uint32_t i = 0; i < count; i++)
                {
                    const Native::Particle& p = particles[i];
                    const Native::ParticleBeam& b = *p.beam;
                    put_particle(all + i * size, p);
                    const uint32_t at = all + i * size + kHead;
                    put_vector(at, b.source), put_vector(at + 12, b.source_way), put(at + 24, b.source_strength), put_vector(at + 28, b.target), put_vector(at + 40, b.target_way), put(at + 52, b.target_strength);
                    Write32(at + 56, uint32_t(b.arrived) << 31), Write32(at + 60, uint32_t(b.bends)), put_vector(at + 64, b.way), put(at + 76, b.step), Write32(at + 80, uint32_t(b.steps)), put(at + 84, b.part);
                    Write32(at + 88, uint32_t(b.triangles));
                    for (uint32_t k = 0; k < points; k++)
                        put_vector(at + 96 + 12 * k, b.points[k]);
                    if (look.trembles)
                    {
                        put(at + noise_at, b.noise_time), put(at + noise_at + 4, b.noise_step);
                        for (uint32_t k = 0; k < room; k++)
                        {
                            put_vector(at + noise_at + 8 + 12 * k, b.noise[k]);
                            if (look.glides)
                                put_vector(at + next_at + 12 * k, b.next_noise[k]);
                        }
                        if (look.scales)
                            put(at + scale_at, b.noise_scale);
                    }
                    for (uint32_t k = 0; k < b.taper.size(); k++)
                        put(at + (look.trembles ? taper_at : 96 + 12 * points) + 4 * k, b.taper[k]);
                }
                Write32(data + 48, count), Write32(data + 52, size), Write32(data + 56, all), Write32(data + 68, indices), put(data + 80, look.width);
                Write32(data + 188, uint32_t(look.up_step)), Write32(data + 192, kHead), Write32(data + 196, points ? kHead + 96 : ~0u);
                Write32(data + 200, look.trembles ? kHead + noise_at : ~0u), Write32(data + 204, look.trembles ? kHead + noise_at + 4 : ~0u), Write32(data + 208, look.trembles ? kHead + noise_at + 8 : ~0u);
                Write32(data + 212, look.trembles && look.glides ? kHead + next_at : ~0u), Write32(data + 216, !look.tapers ? ~0u : kHead + (look.trembles ? taper_at : 96 + 12 * points));
                Write32(data + 220, look.trembles && look.scales ? kHead + scale_at : ~0u);
                Write32(data + 224, look.trembles), Write32(data + 232, look.glides), Write32(data + 236, look.source_known), Write32(data + 240, look.target_known), Write32(data + 244, look.end_trembles);
                Write32(data + 248, uint32_t(look.sheets)), Write32(data + 252, uint32_t(look.frequency)), Write32(data + 256, uint32_t(look.sections)), put(data + 260, look.range), put(data + 264, look.strength);
                put_vector(data + 268, look.speed), put(data + 280, look.lock_time), put(data + 284, look.lock_radius), put(data + 288, look.tension), put(data + 296, look.tile_distance);
                Write32(data + 300, uint32_t(look.tapers) << 24), Write32(data + 304, points), Write32(data + 328, corners_at);

                PPCContext& ctx = NewContext();
                ctx.r3.u64 = data, ctx.r4.u64 = look.trembles ? proxy : view, ctx.r5.u64 = view;
                const uint32_t code = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), look.trembles ? kTrembling : kStill));
                Count& here = !look.trembles ? still : points ? bent : trembling;
                try
                {
                    const Native::Scene::Strips ours = Native::Scene::CornersOfBeams(particles, look, { eye, { 0, 1, 0 } });
                    Values values;
                    corners(values, corners_at, ours, kCorner, false);
                    for (uint32_t i = 0; look.trembles && i < count; i++) // what trembles has moved on
                        for (uint32_t k = 0; k < room * 3; k++)
                            both(values, Read32(all + i * size + kHead + noise_at + 8 + 4 * k), (&particles[i].beam->noise[k / 3].x)[k % 3]);
                    judge(here, code, values);
                }
                catch (const std::runtime_error& e)
                {
                    here.left++, here.reasons[e.what()]++;
                }
                g_watching = false;
                PutBack();
            }

            for (uint32_t round = 0; round < 400; round++)
            {
                constexpr uint32_t kSize = 400;
                using Part = Native::ParticleTrail;
                Native::Scene::TrailLook look;
                look.width = between(0.5f, 3), look.step = between(20, 200), look.bend = numbers() % 2 ? between(0, 25) : 0.0f, look.tiles = numbers() % 2, look.faces = numbers() % 3 != 0, look.has_parameters = numbers() % 2;
                const Native::Vector eye = anywhere(4000);
                std::vector<Native::Particle> particles;
                for (uint32_t k = 1 + numbers() % 3; k > 0; k--)
                {
                    const int32_t first = int32_t(particles.size()), length = int32_t(1 + numbers() % 8);
                    Native::Vector at = anywhere(900);
                    for (int32_t i = 0; i < length; i++)
                    {
                        Native::Particle& p = particles.emplace_back(any_particle());
                        const Native::Vector by = anywhere(120);
                        p.place = at, at = at + by;
                        Part& t = p.trail.emplace();
                        t.number = first + i, t.previous = i > 0 ? first + i - 1 : -1, t.next = i + 1 < length ? first + i + 1 : -1;
                        t.part = i == 0 ? (length > 1 && numbers() % 3 == 0 ? Part::Dead : Part::Start) : i + 1 == length ? Part::End : Part::Middle;
                        t.slope = numbers() % 10 ? by : Native::Vector{}, t.up = anywhere(1), t.tile = between(0, 9);
                    }
                }
                const uint32_t count = uint32_t(particles.size());
                g_arena = kArena, g_watching = true;
                const uint32_t all = Allocate(count * kSize), indices = Allocate(64), emitter = Allocate(600), rules = Allocate(112), data = Allocate(360), view = Allocate(900);
                for (uint32_t i = 0; i < 32; i += 2)
                    Write32(indices + 2 * i, i << 16 | (i + 1));
                for (uint32_t i = 0; i < count; i++)
                {
                    put_particle(all + i * kSize, particles[i]);
                    const Part& t = *particles[i].trail;
                    const uint32_t at = all + i * kSize + kHead, kinds[] = { 0, 1, 2, 4, 8 };
                    Write32(at, kinds[t.part] << 28 | (uint32_t(t.previous) & 0x3FFF) << 14 | (uint32_t(t.next) & 0x3FFF));
                    put(at + 20, t.tile), put_vector(at + 36, t.slope), put_vector(at + 48, t.up);
                }
                Write32(emitter + 20, kHead), Write32(emitter + 64, all), Write32(emitter + 68, indices), Write32(emitter + 208, kSize), Write32(emitter + 212, count), Write32(emitter + 412, rules);
                put(rules + 104, look.step), put(rules + 108, look.bend);
                PPCContext& counts = NewContext();
                counts.r3.u64 = emitter;
                uint32_t code = RunOriginal(counts, PPC_LOOKUP_FUNC(GuestMemory::Base(), kCount));
                const bool enough = Native::Scene::CountTrail(particles, look);
                Values values{ { int32_t(Read32(emitter + 336)) > 0, enough } };
                for (uint32_t i = 0; i < count; i++)
                {
                    const Part& t = *particles[i].trail;
                    if (t.next >= 0 || t.previous >= 0)
                        values.push_back({ Read32(all + i * kSize + kHead + 24) >> 16 & 0xFF, t.pictured });
                    if (t.previous < 0)
                        values.push_back({ Read32(all + i * kSize + kHead + 8), uint32_t(t.triangles) });
                }
                judge(counted, code, values);

                const uint32_t all_corners = Read32(emitter + 332), each = look.has_parameters ? 88 : 72, corners_at = Allocate((all_corners + 1) * each);
                for (uint32_t i = 0; i < 16; i++)
                    put(view + 96 + 4 * i, i % 5 == 0 ? 1.0f : 0.0f);
                put_vector(view + 96 + 48, { -eye.x, -eye.y, -eye.z });
                Write32(corners_at + all_corners * each, kUnset);
                Write32(data + 24, look.has_parameters), Write32(data + 44, all_corners), Write32(data + 48, corners_at), Write32(data + 72, look.tiles ? 0x04000000 : 0), Write32(data + 96, count), Write32(data + 100, kSize);
                Write32(data + 104, all), Write32(data + 116, indices), put(data + 128, look.width), Write32(data + 172, look.has_parameters ? 240 : 0), Write32(data + 228, kHead), Write32(data + 248, look.faces ? 0 : 0x40000000);
                PPCContext& fill = NewContext();
                fill.r3.u64 = data, fill.r6.u64 = view;
                code = code ? code : RunOriginal(fill, PPC_LOOKUP_FUNC(GuestMemory::Base(), kTrail));
                values.clear();
                corners(values, corners_at, Native::Scene::CornersOfTrail(particles, look, { eye, { 0, 0, 1 } }), each, true);
                judge(trail, code, values);
                g_watching = false;
                PutBack();
            }
            Count older{ "corners of trails of the older kind" };
            for (uint32_t round = 0; round < 400; round++) // 8288E9D0 counts, 828D5290 draws
            {
                constexpr uint32_t kSize = 400;
                using Part = Native::ParticleTrail;
                Native::Scene::OlderTrailLook look;
                look.width = between(0.5f, 3), look.steps = int32_t(1 + numbers() % 5), look.strength = int32_t(numbers() % 40), look.begins_at_start = numbers() % 2, look.from = anywhere(900), look.ahead = anywhere(2);
                const Native::Vector eye = anywhere(4000);
                std::vector<Native::Particle> particles;
                const int32_t length = int32_t(1 + numbers() % 9);
                Native::Vector at = numbers() % 8 ? anywhere(900) : look.from;
                for (int32_t i = 0; i < length; i++)
                {
                    Native::Particle& p = particles.emplace_back(any_particle());
                    const Native::Vector by = anywhere(120);
                    p.place = at, at = numbers() % 8 ? at + by : at;
                    Part& t = p.trail.emplace();
                    t.number = i, t.previous = i - 1, t.next = i + 1 < length ? i + 1 : -1, t.part = i == 0 ? Part::Start : i + 1 == length ? Part::End : Part::Middle;
                    t.slope = numbers() % 3 ? Native::Vector{ by.x * 0.01f, by.y * 0.01f, by.z * 0.01f } : Native::Vector{};
                }
                for (uint32_t k = numbers() % 3; k > 0; k--) // some that belong to none
                    particles.emplace_back(any_particle()).trail.emplace().number = 100 + int32_t(k);
                const uint32_t count = uint32_t(particles.size());
                g_arena = kArena, g_watching = true;
                const uint32_t all = Allocate(count * kSize), indices = Allocate(64), emitter = Allocate(600), rules = Allocate(112), data = Allocate(360), view = Allocate(900), proxy = Allocate(400), from = Allocate(12);
                for (uint32_t i = 0; i < 32; i += 2)
                    Write32(indices + 2 * i, i << 16 | (i + 1));
                for (uint32_t i = 0; i < count; i++)
                {
                    put_particle(all + i * kSize, particles[i]);
                    const Part& t = *particles[i].trail;
                    const uint32_t there = all + i * kSize + kHead, kinds[] = { 0, 1, 2, 4, 8 };
                    Write32(there, kinds[t.part] << 28 | (uint32_t(t.previous) & 0x3FFF) << 14 | (uint32_t(t.next) & 0x3FFF));
                    put_vector(there + 24, t.slope);
                }
                Write32(emitter + 20, kHead), Write32(emitter + 64, all), Write32(emitter + 68, indices), Write32(emitter + 208, kSize), Write32(emitter + 212, count), Write32(emitter + 332, rules);
                Write32(rules + 72, uint32_t(look.steps)), Write32(rules + 88, 1), Write32(rules + 100, look.begins_at_start ? 0x80000000u : 0);
                PPCContext& counts = NewContext();
                counts.r3.u64 = emitter;
                uint32_t code = RunOriginal(counts, PPC_LOOKUP_FUNC(GuestMemory::Base(), 0x8288E9D0));
                const Native::Scene::Strips ours = Native::Scene::CornersOfOlderTrail(particles, look, { eye, { 0, 1, 0 } });
                Values values;
                if (const uint32_t triangles = Read32(all + kHead + 8); triangles > 0) // of a place alone it makes corners that no triangle uses
                {
                    const uint32_t all_corners = Read32(emitter + 380), corners_at = Allocate((all_corners + 1) * kCorner);
                    for (uint32_t i = 0; i < 16; i++)
                        put(view + 96 + 4 * i, i % 5 == 0 ? 1.0f : 0.0f);
                    put_vector(view + 96 + 48, { -eye.x, -eye.y, -eye.z }), put_vector(proxy + 32, look.ahead), put_vector(from, look.from);
                    Write32(corners_at + all_corners * kCorner, kUnset);
                    Write32(data + 48, count), Write32(data + 52, kSize), Write32(data + 56, all), Write32(data + 68, indices), put(data + 80, look.width), Write32(data + 180, kHead), Write32(data + 196, 1);
                    Write32(data + 200, uint32_t(look.steps)), Write32(data + 204, uint32_t(look.strength)), Write32(data + 224, from), Write32(data + 312, corners_at), Write32(data + 336, look.begins_at_start);
                    PPCContext& fill = NewContext();
                    fill.r3.u64 = data, fill.r4.u64 = proxy, fill.r5.u64 = view;
                    code = code ? code : RunOriginal(fill, PPC_LOOKUP_FUNC(GuestMemory::Base(), 0x828D5290));
                    values.push_back({ triangles + 2, uint32_t(ours.corners.size()) });
                    uint32_t place = corners_at;
                    for (const Native::Scene::ParticleCorner& c : ours.corners)
                    {
                        const auto here = std::bit_cast<std::array<float, 26>>(c);
                        for (uint32_t k = 0; k < 16; k++)
                            both(values, Read32(place + 4 * k), here[k]);
                        place += kCorner;
                    }
                    values.push_back({ Read32(place), kUnset });
                }
                else
                    values.push_back({ 0, uint32_t(ours.corners.size()) });
                judge(older, code, values);
                g_watching = false;
                PutBack();
            }
            for (Count* const count : { &still, &trembling, &bent, &counted, &trail, &older })
                Report(count->title, count->good, count->bad, count->left, count->reasons, functions, compared, untested, wrong, runs, abandoned, missing);
        }
