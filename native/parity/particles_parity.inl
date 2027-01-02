        // Part of the class in script_test.cpp: the emitters of particles, on both sides.

        // A beam's own numbers after those that every particle has. 828A3AB0
        Native::ParticleBeam BeamFrom(uint32_t at, uint32_t emitter, uint32_t particle, const Native::Emitter& e)
        {
            const auto real = [](uint32_t a) { return std::bit_cast<float>(Read32(a)); };
            Native::ParticleBeam b;
            b.source = VectorAt(at), b.source_way = VectorAt(at + 12), b.source_strength = real(at + 24), b.target = VectorAt(at + 28), b.target_way = VectorAt(at + 40), b.target_strength = real(at + 52);
            const uint32_t bits = Read32(at + 56);
            b.arrived = bits >> 31, b.most_noise = int32_t(bits >> 12 & 0xFFF);
            b.bends = int32_t(Read32(at + 60)), b.way = VectorAt(at + 64), b.step = real(at + 76), b.steps = int32_t(Read32(at + 80)), b.part = real(at + 84), b.triangles = int32_t(Read32(at + 88));
            uint32_t next = at + 96;
            const auto vectors = [&](std::vector<Native::Vector>& to, int32_t count) {
                for (int32_t i = 0; i < count; i++, next += 12)
                    to.push_back(VectorAt(next));
            };
            const int32_t points = Native::Field<int32_t>(m_machine, *e.beams.type, u"InterpolationPoints");
            vectors(b.points, points);
            int32_t taper = points > 0 ? points + 1 : 2;
            if (ScriptObject* noise = e.beams.noise; noise && Native::Field<bool>(m_machine, *noise, u"bLowFreq_Enabled"))
            {
                const int32_t room = Native::Field<int32_t>(m_machine, *noise, u"Frequency") + 1, each = Native::Field<int32_t>(m_machine, *noise, u"NoiseTessellation");
                b.noise_time = real(next), b.noise_step = real(next + 4), next += 8;
                vectors(b.noise, room);
                if (Native::Field<bool>(m_machine, *noise, u"bSmooth"))
                    vectors(b.next_noise, room);
                if (Native::Field<bool>(m_machine, *noise, u"bApplyNoiseScale"))
                    b.noise_scale = real(next), next += 4;
                taper = (room + 1) * (each ? each : 1);
            }
            if (Native::Field<uint8_t>(m_machine, *e.beams.type, u"TaperMethod"))
                for (int32_t i = 0; i < taper; i++, next += 4)
                    b.taper.push_back(real(next));
            const auto change = [&](uint32_t offset, Native::BeamChange& c) {
                if (offset == 0xFFFFFFFF)
                    return;
                const uint32_t there = particle + offset, flags = Read32(there);
                const auto kind = [&](uint32_t k) { return Native::BeamChange::Kind{ (flags << k >> 31) != 0, (flags << (k + 1) >> 31) != 0 }; };
                c.place_kind = kind(0), c.way_kind = kind(2), c.strength_kind = kind(4);
                c.place = VectorAt(there + 4), c.way = VectorAt(there + 16), c.strength = real(there + 28);
            };
            change(Read32(emitter + 352), b.source_change), change(Read32(emitter + 360), b.target_change);
            return b;
        }

        // What the original's emitter holds. Its places are those that its own functions use (82869BC8, 8286A388, 8286A628, 8286D768).
        std::unique_ptr<Native::Emitter> EmitterFrom(uint32_t at)
        {
            const auto real = [](uint32_t a) { return std::bit_cast<float>(Read32(a)); };
            const auto vector = [](uint32_t a) { return VectorAt(a); };
            const auto four = [&](uint32_t a) { return std::array<float, 4>{ real(a), real(a + 4), real(a + 8), real(a + 12) }; };
            const auto find = [&](uint32_t map, const ScriptObject* key) { // 16 bytes for each pair
                for (uint32_t i = 0; i < Read32(map + 4); i++)
                    if (ObjectFrom(Read32(map) + 16 * i) == key)
                        return int32_t(Read32(Read32(map) + 16 * i + 4));
                return -1;
            };
            if (const uint32_t kind = Read32(at); kind != 0x8218D3C8 && kind != 0x8218D498 && kind != 0x8218D568 && kind != 0x8218D638 && kind != 0x8218EEE0 && kind != 0x8218E798)
                throw Native::NotWritten("trails that follow an animation");
            auto made = std::make_unique<Native::Emitter>();
            Native::Emitter& e = *made;
            e.rules = ObjectFrom(at + 4), e.effect = ObjectFrom(at + 8), e.detail = ObjectFrom(at + 16), e.detail_level = int32_t(Read32(at + 12));
            const bool is_mesh = Read32(at) == 0x8218D568, is_beam = Read32(at) == 0x8218D638, is_trail = Read32(at) == 0x8218EEE0;
            const bool is_older = Read32(at) == 0x8218E798;
            if (is_mesh)
                e.mesh = ObjectFrom(at + 332), e.mesh_turns = Read32(at + 340) != 0;
            const bool rests = !e.rules; // after an effect has ended (828AB9F8)
            if (rests && e.detail)
                e.rules = Native::Field<ScriptObject*>(m_machine, *e.detail, u"Outer");
            if (!e.rules)
                return made;
            if (!m_machine.Use(e.rules)->type || !m_program.IsA(e.rules->type->id, m_program.Find(u"Engine.ParticleEmitter")))
                throw std::runtime_error(std::format("an emitter at {:08X} ({:08X}) with rules {:08X} {} and detail {}", at, Read32(at), Read32(at + 4), Plain(e.rules->path), e.detail ? Plain(e.detail->path) : ""));
            Native::PlaceRules(m_machine, m_engine, e);
            e.axis_lock = ObjectFrom(at + 292);
            e.mesh_materials.clear();
            for (uint32_t i = 0; is_mesh && i < Read32(at + 356); i++)
                e.mesh_materials.push_back(ObjectFrom(Read32(at + 352) + 4 * i));
            if (is_beam)
            {
                Native::EmitterBeams& b = e.beams;
                b.type = ObjectFrom(at + 332), b.source = ObjectFrom(at + 336), b.target = ObjectFrom(at + 340), b.noise = ObjectFrom(at + 344), b.source_change = ObjectFrom(at + 348), b.target_change = ObjectFrom(at + 356);
                b.method = uint8_t(Read32(at + 452)), b.most = int32_t(Read32(at + 468)), b.source_actor = ObjectFrom(at + 472), b.target_actor = ObjectFrom(at + 564);
                const auto numbers = [&](uint32_t list, std::vector<float>& to) {
                    for (uint32_t i = 0; i < Read32(list + 4); i++)
                        to.push_back(real(Read32(list) + 4 * i));
                };
                const auto vectors = [&](uint32_t list, std::vector<Native::Vector>& to) {
                    for (uint32_t i = 0; i < Read32(list + 4); i++)
                        to.push_back(vector(Read32(list) + 12 * i));
                };
                vectors(at + 480, b.sources), vectors(at + 492, b.source_ways), numbers(at + 504, b.source_strengths), numbers(at + 552, b.target_strengths), vectors(at + 584, b.targets), vectors(at + 596, b.target_ways);
                const auto rule = [&](uint32_t list, size_t level) { return level < Read32(at + list + 4) ? ObjectFrom(Read32(at + list) + 4 * uint32_t(level)) : nullptr; };
                for (int32_t level = 0; ScriptObject* detail = Native::ObjectIn(m_machine, *e.rules, u"LODLevels", level); level++)
                {
                    const size_t i = size_t(level);
                    b.rules.push_back({ Native::Field<ScriptObject*>(m_machine, *detail, u"TypeDataModule"), rule(376, i), rule(388, i), rule(400, i), rule(412, i), rule(424, i) });
                }
            }
            if (is_trail)
            {
                Native::EmitterTrail& t = e.trail;
                t.type = ObjectFrom(at + 412), t.source = ObjectFrom(at + 420), t.source_actor = ObjectFrom(at + 548);
                t.source_emitter = Read32(at + 564) ? made.get() : nullptr; // only whether there is one
                t.choices = int32_t(Read32(at + 568)), t.chosen = int32_t(Read32(Read32(at + 572))), t.source_age = real(Read32(at + 584)), t.source_age_before = real(Read32(at + 596));
                t.time = real(at + 348), t.spawned = real(Read32(at + 360)), t.last_turn = real(at + 352), t.length = real(Read32(at + 396));
                const auto point = [&](Native::TrailPoint& to, uint32_t from) {
                    const std::array<float, 4> turn = four(Read32(at + from + 12));
                    to = { vector(Read32(at + from)), vector(Read32(at + from + 24)), vector(Read32(at + from + 36)), { turn[0], turn[1], turn[2], turn[3] }, real(Read32(at + from + 48)) };
                };
                point(t.now, 428), point(t.before, 488);
            }
            if (is_older)
            {
                Native::EmitterTrail& t = e.trail;
                t.type = ObjectFrom(at + 332), t.source = ObjectFrom(at + 336), t.older = true, t.flat = (Read32(at + 360) & 0x40000000) != 0;
                t.from = vector(Read32(at + 424)), t.travelled = real(Read32(at + 484));
            }
            const uint32_t flags = Read32(at + 56);
            e.ends_when_stopped = flags >> 31, e.ends_when_done = flags >> 30 & 1, e.halted = (flags & 0x10000000) != 0;
            e.has_images = Read32(at + 28) != 0;
            e.room = int32_t(Read32(at + 216)), e.unspawned = real(at + 220), e.seconds = real(at + 224), e.time = real(at + 228), e.duration = real(at + 296), e.delay = real(at + 312);
            for (uint32_t i = 0; i < Read32(at + 304); i++)
                e.durations.push_back(real(Read32(at + 300) + 4 * i));
            for (uint32_t i = 0; i < Read32(at + 276); i++)
            {
                std::vector<bool>& level = e.burst.emplace_back();
                for (uint32_t k = 0, list = Read32(at + 272) + 12 * i; k < Read32(list + 4); k++)
                    level.push_back(Read32(Read32(list) + 4 * k) != 0);
            }
            e.rounds = int32_t(Read32(at + 284)), e.sort_mode = int32_t(Read32(at + 60));
            e.place = vector(at + 44), e.old_place = vector(at + 232);
            e.bounds.low = vector(at + 244), e.bounds.high = vector(at + 256), e.bounds.any = GuestMemory::Base()[at + 268] != 0;
            e.changed = Read32(at + 288) != 0, e.material = ObjectFrom(at + 324);
            if (const uint32_t own = Read32(at + 132))
            {
                if (int32_t(Read32(at + 24)) != -1)
                    e.meshes = int32_t(Read32(own + Read32(at + 24)));
                for (int32_t i = 0; ScriptObject* rule = Native::ObjectIn(m_machine, *Native::ObjectIn(m_machine, *e.rules, u"LODLevels", 0), u"Modules", i); i++)
                    if (m_program.IsA(rule->type->id, m_program.Find(u"Engine.ParticleModuleLocationEmitter")))
                        if (const int32_t next = int32_t(Read32(own + uint32_t(find(at + 140, rule)))))
                            e.counters[rule] = next;
            }
            for (uint32_t i = 0; i < Read32(at + 212); i++)
            {
                const uint32_t p = Read32(at + 64) + Read32(at + 208) * GuestMemory::Read16(Read32(at + 68) + 2 * i);
                Native::Particle& q = e.particles.emplace_back();
                q.old_place = vector(p), q.age = real(p + 12), q.place = vector(p + 16), q.over_life = real(p + 28), q.start_velocity = vector(p + 32), q.turned = real(p + 44), q.velocity = vector(p + 48);
                q.start_spin = real(p + 60), q.start_size = vector(p + 64), q.spin = real(p + 76), q.size = vector(p + 80), q.flags = Read32(p + 92), q.colour = four(p + 96), q.start_colour = four(p + 112);
                if (const uint32_t images = Read32(at + 28))
                    q.images = { real(p + images), real(p + images + 4), real(p + images + 8), real(p + images + 12), real(p + images + 16), real(p + images + 20) };
                if (is_mesh)
                    if (const uint32_t turns = p + Read32(at + 344))
                        q.mesh_turned = vector(turns), q.mesh_spin = vector(turns + 12), q.mesh_start_spin = vector(turns + 24);
                if (is_trail || is_older)
                {
                    using Part = Native::ParticleTrail;
                    const uint32_t there = p + Read32(at + 20), links = Read32(there), kind = links >> 28;
                    Part& t = q.trail.emplace();
                    t.part = kind == 8 ? Part::End : kind == 4 ? Part::Start : kind == 2 ? Part::Middle : kind == 1 ? Part::Dead : Part::Loose;
                    const auto neighbour = [](uint32_t n) { return n == 16383 ? -1 : int32_t(n); };
                    t.number = GuestMemory::Read16(Read32(at + 68) + 2 * i), t.previous = neighbour(links >> 14 & 16383), t.next = neighbour(links & 16383);
                    if (is_older)
                        t.slope = vector(there + 24);
                    else
                        t.triangles = int32_t(Read32(there + 8)), t.time = real(there + 12), t.back = real(there + 16), t.tile = real(there + 20), t.between = Read32(there + 32) >> 31;
                    if (is_trail)
                        t.slope = vector(there + 36), t.up = vector(there + 48);
                }
                if (is_beam)
                    q.beam = BeamFrom(p + Read32(at + 20), at, p, e);
                if (e.mesh && Native::Field<bool>(m_machine, *e.mesh, u"bAllowMotionBlur"))
                    q.mesh_number = int32_t(Read32(p + Read32(at + 20)));
                if (const uint32_t numbers = Read32(at + 32))
                    q.parameters = four(p + numbers);
                q.orbits.resize(e.orbits), q.pushes.resize(e.pushes), q.clocks.resize(e.clocks), q.movies.resize(e.movies);
                for (const auto& [rule, k] : e.places)
                {
                    const uint32_t there = p + uint32_t(find(at + 72, rule));
                    const auto is = [&](const char16_t* kind) { return m_program.IsA(rule->type->id, m_program.Find(kind)); };
                    if (is(u"Engine.ParticleModuleOrbit"))
                        q.orbits[size_t(k)] = { vector(there), vector(there + 12), vector(there + 24), vector(there + 36), vector(there + 48), vector(there + 60) };
                    else if (is(u"Engine.ParticleModuleAcceleration"))
                        q.pushes[size_t(k)] = vector(there);
                    else if (is(u"Engine.ParticleModuleSizeScaleByTime"))
                        q.clocks[size_t(k)] = real(there);
                    else
                        q.movies[size_t(k)] = { real(there), int32_t(Read32(there + 4)) };
                }
            }
            if (rests)
                e.rules = nullptr;
            return made;
        }

        void CompareEmitters(const Native::Emitter& a, const Native::Emitter& b, const std::string& who, const std::function<void(const std::string&, const std::string&, const std::string&)>& differ)
        {
            const auto real = [&](const std::string& what, float x, float y) {
                if (std::bit_cast<uint32_t>(x) != std::bit_cast<uint32_t>(y) && !(x == 0.0f && y == 0.0f) && !(std::isnan(x) && std::isnan(y)) && !BothNothing(x, y))
                    differ(who + what, std::format("{:a} ({})", x, x), std::format("{:a} ({})", y, y));
            };
            const auto whole = [&](const std::string& what, int64_t x, int64_t y) {
                if (x != y)
                    differ(who + what, std::to_string(x), std::to_string(y));
            };
            const auto object = [&](const std::string& what, const ScriptObject* x, const ScriptObject* y) {
                if (x != y)
                    differ(who + what, x ? Plain(x->path) : "none", y ? Plain(y->path) : "none");
            };
            const auto vector = [&](const std::string& what, const Native::Vector& x, const Native::Vector& y) { real(what + ".x", x.x, y.x), real(what + ".y", x.y, y.y), real(what + ".z", x.z, y.z); };
            const auto four = [&](const std::string& what, const std::array<float, 4>& x, const std::array<float, 4>& y) {
                for (size_t i = 0; i < 4; i++)
                    real(what + " " + std::to_string(i), x[i], y[i]);
            };
            object("rules", a.rules, b.rules), object("effect", a.effect, b.effect), object("detail", a.detail, b.detail), whole("detail level", a.detail_level, b.detail_level);
            whole("ends when stopped", a.ends_when_stopped, b.ends_when_stopped), whole("ends when done", a.ends_when_done, b.ends_when_done), whole("halted", a.halted, b.halted);
            whole("has images", a.has_images, b.has_images), whole("room", a.room, b.room), real("unspawned", a.unspawned, b.unspawned), real("seconds", a.seconds, b.seconds), real("time", a.time, b.time);
            real("duration", a.duration, b.duration), real("delay", a.delay, b.delay), whole("rounds", a.rounds, b.rounds), whole("sort mode", a.sort_mode, b.sort_mode);
            whole("durations", int64_t(a.durations.size()), int64_t(b.durations.size()));
            for (size_t i = 0; i < std::min(a.durations.size(), b.durations.size()); i++)
                real("duration " + std::to_string(i), a.durations[i], b.durations[i]);
            whole("levels of bursts", int64_t(a.burst.size()), int64_t(b.burst.size()));
            for (size_t i = 0; i < std::min(a.burst.size(), b.burst.size()); i++)
                whole("bursts " + std::to_string(i), a.burst[i] == b.burst[i], true);
            vector("place", a.place, b.place), vector("old place", a.old_place, b.old_place);
            // The console's vminfp and vmaxfp give no number as soon as one of the two is none; the PC's instruction for them in the
            // reference gives the second. So a space with such an end, turned with its effect (8234FBF0), cannot be compared.
            const auto broken = [](const Native::Vector& v) { return std::isnan(v.x) || std::isnan(v.y) || std::isnan(v.z); };
            whole("has bounds", a.bounds.any, b.bounds.any);
            if (!broken(b.bounds.low) && !broken(b.bounds.high))
                vector("low", a.bounds.low, b.bounds.low), vector("high", a.bounds.high, b.bounds.high);
            whole("changed", a.changed, b.changed), object("material", a.material, b.material), object("axis lock", a.axis_lock, b.axis_lock), object("mesh", a.mesh, b.mesh);
            {
                const Native::EmitterBeams &x = a.beams, &y = b.beams;
                const auto rules = [&](const std::string& what, const Native::BeamRules& v, const Native::BeamRules& w) {
                    object(what + "type", v.type, w.type), object(what + "source", v.source, w.source), object(what + "target", v.target, w.target), object(what + "noise", v.noise, w.noise), object(what + "source change", v.source_change, w.source_change), object(what + "target change", v.target_change, w.target_change);
                };
                rules("beams' ", x, y), whole("beams' levels", int64_t(x.rules.size()), int64_t(y.rules.size()));
                for (size_t i = 0; i < std::min(x.rules.size(), y.rules.size()); i++)
                    rules("beams' level " + std::to_string(i) + " ", x.rules[i], y.rules[i]);
                whole("beams' method", x.method, y.method), whole("beams' most", x.most, y.most), object("beams' source actor", x.source_actor, y.source_actor), object("beams' target actor", x.target_actor, y.target_actor);
                const auto vectors = [&](const std::string& what, const std::vector<Native::Vector>& v, const std::vector<Native::Vector>& w) {
                    whole(what + " count", int64_t(v.size()), int64_t(w.size()));
                    for (size_t k = 0; k < std::min(v.size(), w.size()); k++)
                        vector(what, v[k], w[k]);
                };
                vectors("given source", x.sources, y.sources), vectors("given source way", x.source_ways, y.source_ways), vectors("given target", x.targets, y.targets), vectors("given target way", x.target_ways, y.target_ways);
                whole("given strengths", x.source_strengths == y.source_strengths && x.target_strengths == y.target_strengths, true);
            }
            {
                const Native::EmitterTrail &x = a.trail, &y = b.trail;
                object("trail's type", x.type, y.type), object("trail's source", x.source, y.source), object("trail's actor", x.source_actor, y.source_actor), whole("trail's emitter", x.source_emitter != nullptr, y.source_emitter != nullptr);
                whole("trail's particle", x.chosen, y.chosen), whole("trail's choices", x.choices, y.choices), real("age of its source", x.source_age, y.source_age), real("age before", x.source_age_before, y.source_age_before);
                real("trail's time", x.time, y.time), real("trail spawned", x.spawned, y.spawned), real("trail's last turn", x.last_turn, y.last_turn), real("trail's length", x.length, y.length);
                const auto point = [&](const std::string& what, const Native::TrailPoint& v, const Native::TrailPoint& w) {
                    vector(what + "place", v.place, w.place), vector(what + "up", v.up, w.up), vector(what + "way", v.way, w.way), real(what + "strength", v.strength, w.strength);
                    four(what + "turn", { v.turn.x, v.turn.y, v.turn.z, v.turn.w }, { w.turn.x, w.turn.y, w.turn.z, w.turn.w });
                };
                whole("trail is older", x.older, y.older), whole("trail is flat", x.flat, y.flat), vector("trail drawn last", x.from, y.from), real("way since", x.travelled, y.travelled);
                point("trail now: ", x.now, y.now), point("trail before: ", x.before, y.before);
            }
            whole("mesh turns", a.mesh_turns, b.mesh_turns), whole("meshes", a.meshes, b.meshes), whole("mesh materials", a.mesh_materials == b.mesh_materials, true);
            for (const auto& [rule, next] : a.counters)
                whole("counter", next, b.counters.contains(rule) ? b.counters.at(rule) : 0);
            whole("particles", int64_t(a.particles.size()), int64_t(b.particles.size()));
            for (size_t i = 0; i < std::min(a.particles.size(), b.particles.size()); i++)
            {
                const Native::Particle &p = a.particles[i], &q = b.particles[i];
                const std::string n = "particle " + std::to_string(i) + " ";
                vector(n + "old place", p.old_place, q.old_place), real(n + "age", p.age, q.age), vector(n + "place", p.place, q.place), real(n + "over life", p.over_life, q.over_life), vector(n + "start velocity", p.start_velocity, q.start_velocity);
                real(n + "turned", p.turned, q.turned), vector(n + "velocity", p.velocity, q.velocity), real(n + "start spin", p.start_spin, q.start_spin), vector(n + "start size", p.start_size, q.start_size), real(n + "spin", p.spin, q.spin);
                vector(n + "size", p.size, q.size), whole(n + "flags", p.flags, q.flags), four(n + "colour", p.colour, q.colour), four(n + "start colour", p.start_colour, q.start_colour);
                real(n + "image changed", p.images.changed, q.images.changed), real(n + "across", p.images.across, q.images.across), real(n + "down", p.images.down, q.images.down), real(n + "blend", p.images.blend, q.images.blend);
                real(n + "next across", p.images.next_across, q.images.next_across), real(n + "next down", p.images.next_down, q.images.next_down);
                vector(n + "mesh turned", p.mesh_turned, q.mesh_turned), vector(n + "mesh spin", p.mesh_spin, q.mesh_spin), vector(n + "mesh start spin", p.mesh_start_spin, q.mesh_start_spin), whole(n + "mesh number", p.mesh_number, q.mesh_number);
                four(n + "parameter", p.parameters, q.parameters);
                whole(n + "is part of a trail", p.trail.has_value(), q.trail.has_value());
                if (p.trail && q.trail)
                {
                    const Native::ParticleTrail &x = *p.trail, &y = *q.trail;
                    const auto at = [](const Native::Emitter& e, int32_t number) -> int64_t { // the original names a neighbour by its place in memory
                        for (size_t k = 0; k < e.particles.size(); k++)
                            if (number >= 0 && e.particles[k].trail && e.particles[k].trail->number == number)
                                return int64_t(k);
                        return -1;
                    };
                    whole(n + "part", x.part, y.part);
                    if (x.part != Native::ParticleTrail::Loose)
                        whole(n + "newer", at(a, x.previous), at(b, y.previous)), whole(n + "older", at(a, x.next), at(b, y.next));
                    real(n + "made", x.time, y.time), real(n + "back", x.back, y.back), real(n + "tile", x.tile, y.tile), whole(n + "between", x.between, y.between), whole(n + "trail's triangles", x.triangles, y.triangles);
                    vector(n + "slope", x.slope, y.slope), vector(n + "up", x.up, y.up);
                    (a.trail.older ? m_older_points : m_points_compared)++;
                }
                whole(n + "is a beam", p.beam.has_value(), q.beam.has_value());
                if (p.beam && q.beam)
                {
                    const Native::ParticleBeam &x = *p.beam, &y = *q.beam;
                    vector(n + "source", x.source, y.source), vector(n + "source way", x.source_way, y.source_way), real(n + "source strength", x.source_strength, y.source_strength);
                    vector(n + "target", x.target, y.target), vector(n + "target way", x.target_way, y.target_way), real(n + "target strength", x.target_strength, y.target_strength);
                    whole(n + "arrived", x.arrived, y.arrived), whole(n + "most noise", x.most_noise, y.most_noise), whole(n + "bends", x.bends, y.bends), vector(n + "way", x.way, y.way), real(n + "step", x.step, y.step);
                    whole(n + "steps", x.steps, y.steps), real(n + "part", x.part, y.part), whole(n + "triangles", x.triangles, y.triangles), real(n + "noise time", x.noise_time, y.noise_time), real(n + "noise step", x.noise_step, y.noise_step), real(n + "noise scale", x.noise_scale, y.noise_scale);
                    const auto vectors = [&](const std::string& what, const std::vector<Native::Vector>& v, const std::vector<Native::Vector>& w) {
                        whole(what + " count", int64_t(v.size()), int64_t(w.size()));
                        for (size_t k = 0; k < std::min(v.size(), w.size()); k++)
                            vector(what + " " + std::to_string(k), v[k], w[k]);
                    };
                    vectors(n + "point", x.points, y.points), vectors(n + "noise", x.noise, y.noise), vectors(n + "next noise", x.next_noise, y.next_noise);
                    whole(n + "taper count", int64_t(x.taper.size()), int64_t(y.taper.size()));
                    for (size_t k = 0; k < std::min(x.taper.size(), y.taper.size()); k++)
                        real(n + "taper " + std::to_string(k), x.taper[k], y.taper[k]);
                    const auto change = [&](const std::string& what, const Native::BeamChange& v, const Native::BeamChange& w) {
                        const auto kind = [&](const Native::BeamChange::Kind& f, const Native::BeamChange::Kind& g) { whole(what + " kind", f.changes + 2 * f.scales, g.changes + 2 * g.scales); };
                        kind(v.place_kind, w.place_kind), kind(v.way_kind, w.way_kind), kind(v.strength_kind, w.strength_kind);
                        vector(what + " place", v.place, w.place), vector(what + " way", v.way, w.way), real(what + " strength", v.strength, w.strength);
                    };
                    change(n + "source change", x.source_change, y.source_change), change(n + "target change", x.target_change, y.target_change);
                    m_beams_compared++;
                }
                for (size_t k = 0; k < std::min(p.orbits.size(), q.orbits.size()); k++)
                {
                    const Native::ParticleOrbit &x = p.orbits[k], &y = q.orbits[k];
                    const std::string o = n + "orbit " + std::to_string(k) + " ";
                    vector(o + "start", x.start, y.start), vector(o + "offset", x.offset, y.offset), vector(o + "turned", x.turned, y.turned), vector(o + "start rate", x.start_rate, y.start_rate), vector(o + "rate", x.rate, y.rate), vector(o + "before", x.before, y.before);
                }
                for (size_t k = 0; k < std::min(p.pushes.size(), q.pushes.size()); k++)
                    vector(n + "push", p.pushes[k], q.pushes[k]);
                for (size_t k = 0; k < std::min(p.clocks.size(), q.clocks.size()); k++)
                    real(n + "clock", p.clocks[k], q.clocks[k]);
                for (size_t k = 0; k < std::min(p.movies.size(), q.movies.size()); k++)
                    real(n + "movie time", p.movies[k].time, q.movies[k].time), whole(n + "movie image", p.movies[k].image, q.movies[k].image);
            }
        }

        // Emitters of the memory file, and new ones for each Engine.ParticleEmitter, that go on for some frames
        void RunParticles(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            enum Way { kNew, kLive, kWays };
            static constexpr const char* kNames[] = { "new emitters of particles", "emitters of particles that go on" };
            m_loose_emitters = true;
            uint32_t round = 0, good[kWays] = {}, bad[kWays] = {}, left[kWays] = {};
            uint64_t seen = 0, meshes = 0;
            std::map<std::string, uint32_t> reasons[kWays];
            std::map<uint32_t, ScriptObject*> rules, effects;
            std::vector<uint32_t> live;
            for (const auto& [at, o] : m_by_address)
                if (o->type && !m_world.IsClassDefault(*o) && m_to_guest.contains(o) && m_to_guest.at(o) == at && o->path.find(u"Default__") == std::u16string::npos)
                {
                    if (m_program.IsA(o->type->id, m_program.Find(u"Engine.ParticleEmitter")) && Read32(at + 84))
                        rules.emplace(at, o);
                    if (m_program.IsA(o->type->id, m_program.Find(u"Engine.ParticleSystemComponent")))
                    {
                        effects.emplace(at, o);
                        for (uint32_t i = 0; i < Read32(at + 492); i++)
                            if (const uint32_t one = Read32(Read32(at + 488) + 4 * i))
                                live.push_back(one);
                    }
                }
            std::vector<ScriptObject*> all_effects;
            for (const auto& [at, o] : effects)
                all_effects.push_back(o);
            std::vector<std::pair<uint32_t, ScriptObject*>> subjects(rules.begin(), rules.end());
            const size_t fresh = subjects.size();
            for (uint32_t one : live)
                subjects.emplace_back(one, nullptr);
            m_vectors = true;
            for (size_t s = 0; s < subjects.size(); s++)
                for (uint32_t i = 0; i < m_rounds * (s < fresh ? 1 : 10); i++, round++)
                {
                    if (round % g_parts != g_part)
                        continue;
                    const Way way = s < fresh ? kNew : kLive;
                    if (m_only.size() > 10 && std::string(kNames[way]).find(m_only.substr(10)) == std::string::npos)
                        continue;
                    const uint32_t of = subjects[s].first;
                    ScriptObject* const rule = way == kNew ? subjects[s].second : ObjectFrom(of + 4);
                    m_shown = bad[way] ? m_show : 0;
                    g_running = kNames[way] + std::string(" ") + (rule ? Plain(rule->path) : "");
                    g_arena = kArena;
                    std::memset(GuestMemory::Base() + kArena, 0, 0x200000);
                    m_random.seed(round + g_from);
                    g_runs++;
                    ScriptObject* const effect = way == kNew ? all_effects[Pick(uint32_t(all_effects.size()))] : ObjectFrom(of + 8);
                    if (!effect || !rule)
                        continue;
                    ScriptObject& c = *m_machine.Use(effect);
                    m_machine.Use(rule);
                    std::vector<Put> puts;
                    const auto put = [&](const char16_t* name) -> std::byte* {
                        const ObjectVariable& v = *c.type->by_name.at({ m_world.Names().Index(name), 0 });
                        puts.push_back({ &c, &v, std::make_unique<Block>(v) });
                        Native::CopyValue(v, puts.back().value->data, c.data + v.offset);
                        return puts.back().value->data;
                    };
                    const auto small = [&](float most) { return (float(Pick(20001)) / 10000.0f - 1.0f) * most; };
                    const auto somewhere = [&] {
                        const int32_t a = Pick(2) ? int32_t(Pick(65536)) : 0, b = Pick(2) ? int32_t(Pick(65536)) : 0;
                        Native::Matrix r = Native::Matrix::FromRotationAndOrigin({ a, b, a / 2 }, { small(3000), small(3000), small(500) });
                        if (const float by = Pick(3) ? 1.0f : 1.0f + small(0.5f); by != 1.0f)
                            for (size_t k = 0; k < 9; k++)
                                r.m[k / 3][k % 3] *= by;
                        return r;
                    };
                    if (Pick(2))
                        As<Native::Matrix>(put(u"LocalToWorld")) = somewhere();
                    if (Pick(3) == 0)
                        As<float>(put(u"Scale")) = 1.0f + small(0.9f), As<Native::Vector>(put(u"Scale3D")) = { 1.0f + small(0.9f), 1.0f + small(0.9f), 1.0f + small(2.0f) };
                    if (Pick(4) == 0)
                        As<bool>(put(u"AbsoluteScale")) = true;
                    if (Pick(4) == 0)
                        As<float>(put(u"EmitterDelay")) = float(Pick(20)) * 0.01f;
                    As<bool>(put(u"bJustAttached")) = Pick(3) == 0;
                    As<bool>(put(u"bWarmingUp")) = Pick(6) == 0;
                    if (Pick(3) == 0)
                        As<bool>(put(u"bSkipSpawnCountCheck")) = Pick(2);
                    if (Pick(2))
                        As<Native::Vector>(put(u"PartSysVelocity")) = { small(300), small(300), small(300) };

                    const auto is = [&](const ScriptObject* o, const char16_t* kind) { return o && m_program.IsA(o->type->id, m_program.Find(kind)); };
                    ScriptObject* const finest = Native::ObjectIn(m_machine, *rule, u"LODLevels", 0);
                    ScriptObject* const type = finest ? Native::Field<ScriptObject*>(m_machine, *finest, u"TypeDataModule") : nullptr;
                    const bool is_beam = is(type, u"Engine.ParticleModuleTypeDataBeam2");
                    if (is_beam && way == kNew && Pick(3)) // the levels use few of the ways a beam can be made
                    {
                        const auto set = [&](ScriptObject& o, const char16_t* name, auto value) {
                            const ObjectVariable& v = *m_machine.Use(&o)->type->by_name.at({ m_world.Names().Index(name), 0 });
                            puts.push_back({ &o, &v, std::make_unique<Block>(v) });
                            As<decltype(value)>(puts.back().value->data) = value;
                        };
                        const auto flags = [&](ScriptObject& o, std::initializer_list<const char16_t*> names) {
                            for (const char16_t* name : names)
                                if (Pick(2))
                                    set(o, name, Pick(2) != 0);
                        };
                        if (Pick(2))
                            set(*type, u"BeamMethod", uint8_t(Pick(2)));
                        if (Pick(2))
                            set(*type, u"InterpolationPoints", int32_t(Pick(Pick(2) ? 3 : 12)));
                        if (Pick(2))
                            set(*type, u"Speed", Pick(2) ? float(Pick(5000)) : 0.0f);
                        if (Pick(3) == 0)
                            set(*type, u"MaxBeamCount", int32_t(Pick(5)));
                        if (Pick(3) == 0)
                            set(*type, u"TaperMethod", uint8_t(Pick(3)));
                        flags(*type, { u"bAlwaysOn" });
                        for (int32_t k = 0; ScriptObject* one = Native::ObjectIn(m_machine, *finest, u"Modules", k); k++)
                        {
                            m_machine.Use(one);
                            if (is(one, u"Engine.ParticleModuleBeamSource"))
                            {
                                if (Pick(2))
                                    set(*one, u"SourceMethod", uint8_t(Pick(5)));
                                if (Pick(2))
                                    set(*one, u"SourceTangentMethod", uint8_t(Pick(4)));
                                flags(*one, { u"bSourceAbsolute", u"bLockSource", u"bLockSourceTangent", u"bLockSourceStength" });
                            }
                            else if (is(one, u"Engine.ParticleModuleBeamTarget"))
                            {
                                if (Pick(2))
                                    set(*one, u"TargetMethod", uint8_t(Pick(5)));
                                if (Pick(2))
                                    set(*one, u"TargetTangentMethod", uint8_t(Pick(4)));
                                if (Pick(3) == 0)
                                    set(*one, u"LockRadius", float(Pick(200)));
                                flags(*one, { u"bTargetAbsolute", u"bLockTarget", u"bLockTargetTangent", u"bLockTargetStength" });
                            }
                            else if (is(one, u"Engine.ParticleModuleBeamNoise"))
                            {
                                if (Pick(2))
                                    set(*one, u"Frequency", int32_t(1 + Pick(12)));
                                if (Pick(3) == 0)
                                    set(*one, u"Frequency_LowRange", int32_t(Pick(4)));
                                if (Pick(2))
                                    set(*one, u"NoiseLockTime", Pick(4) ? float(Pick(20)) * 0.01f : -1.0f);
                                if (Pick(2))
                                    set(*one, u"NoiseTessellation", int32_t(Pick(6)));
                                if (Pick(2))
                                    set(*one, u"FrequencyDistance", float(Pick(300)));
                                flags(*one, { u"bLowFreq_Enabled", u"bSmooth", u"bApplyNoiseScale" });
                            }
                            else if (is(one, u"Engine.ParticleModuleBeamModifier"))
                            {
                                flags(*one, { u"bAbsoluteTangent" });
                                if (Pick(4) == 0)
                                    set(*one, u"ModifierType", uint8_t(Pick(2)));
                            }
                        }
                    }

                    // No saved moment has a trail, so some emitters of pictures become one, with the rules that serve as patterns.
                    const auto pattern = [&](const char16_t* path) -> ScriptObject* {
                        for (const auto& [at, o] : m_by_address)
                            if (o->path == path && m_to_guest.contains(o))
                                return o;
                        return nullptr;
                    };
                    static ScriptObject* const ribbon = pattern(u"Engine.Default__ParticleModuleTypeDataRibbon");
                    static ScriptObject* const older = pattern(u"Engine.Default__ParticleModuleTypeDataTrail2");
                    static ScriptObject* const drawn_by = pattern(u"Engine.Default__ParticleModuleTrailSource");
                    const int32_t last_rule = finest ? Native::Field<Native::ScriptArray>(m_machine, *finest, u"Modules").count - 1 : -1;
                    const bool is_trail = way == kNew && !type && last_rule >= 0 && ribbon && drawn_by && Pick(4) == 0 && [&] {
                        const ScriptObject* const goes = Native::ObjectIn(m_machine, *finest, u"Modules", last_rule); // one that remembers nothing for a particle
                        return !is(goes, u"Engine.ParticleModuleOrbit") && !is(goes, u"Engine.ParticleModuleAcceleration") && !is(goes, u"Engine.ParticleModuleSizeScaleByTime") && !is(goes, u"Engine.ParticleModuleSubUVMovie");
                    }();
                    if (is_trail)
                    {
                        const auto set = [&](ScriptObject& o, const char16_t* name, auto value) {
                            const ObjectVariable& v = *m_machine.Use(&o)->type->by_name.at({ m_world.Names().Index(name), 0 });
                            puts.push_back({ &o, &v, std::make_unique<Block>(v) });
                            As<decltype(value)>(puts.back().value->data) = value;
                        };
                        const bool is_older = older && Pick(2);
                        set(*finest, u"TypeDataModule", is_older ? older : ribbon);
                        if (is_older)
                            set(*older, u"MaxParticleInTrailCount", int32_t(Pick(2) ? Pick(12) : 40)), set(*older, u"MaxTrailCount", int32_t(Pick(3))), set(*older, u"bClearTangents", Pick(4) == 0);
                        set(*ribbon, u"SheetsPerTrail", int32_t(Pick(2))), set(*ribbon, u"MaxTrailCount", int32_t(Pick(3)));
                        set(*ribbon, u"MaxParticleInTrailCount", int32_t(Pick(2) ? Pick(12) : 500));
                        set(*ribbon, u"RenderAxis", uint8_t(1 + Pick(2))); // 0 gives points whatever the original had on its stack
                        set(*ribbon, u"TilingDistance", Pick(2) ? float(Pick(300)) : 0.0f);
                        set(*ribbon, u"bDeadTrailsOnDeactivate", Pick(3) != 0), set(*ribbon, u"bEnablePreviousTangentRecalculation", Pick(3) != 0);
                        set(*drawn_by, u"SourceMethod", uint8_t(is_older ? 0 : Pick(3))), set(*drawn_by, u"SelectionMethod", uint8_t(Pick(2)));
                        std::vector<ScriptName> names;
                        for (const auto& one : Native::ParticlesOf(m_engine).emitters[effect])
                            if (one && one->rules)
                                names.push_back(Native::Field<ScriptName>(m_machine, *one->rules, u"EmitterName"));
                        const Native::ScriptArray& given = Native::Field<Native::ScriptArray>(m_machine, c, u"InstanceParameters");
                        for (int32_t k = 0; k < given.count; k++)
                            names.push_back(Native::InList(m_machine, c, u"InstanceParameters", given, k).Get<ScriptName>(u"Name"));
                        if (!names.empty())
                            set(*drawn_by, u"SourceName", names[Pick(uint32_t(names.size()))]);
                    }

                    enum Doing { kTick, kForce, kRewind, kDetail, kDone, kHalt, kBeam, kEndTrail };
                    struct Step
                    {
                        Doing what = kTick;
                        float seconds = 0;
                        bool stop = false, moves = false;
                        int32_t count = 0, burst = 0;
                        Native::Matrix place;
                        Native::Vector at, velocity;
                        uint32_t beam = 0;
                    };
                    std::vector<Step> steps(1 + Pick(Pick(4) ? 8 : 40));
                    const float usual = 0.01f * float(1 + Pick(Pick(3) ? 5 : 30));
                    for (Step& step : steps)
                    {
                        const uint32_t kind = Pick(30);
                        step.what = kind < 25 ? kTick : Doing(kind - 24);
                        step.seconds = Pick(12) ? usual : float(Pick(200)) * 0.01f;
                        step.stop = Pick(15) == 0;
                        if (is_beam && Pick(4) == 0)
                            step.what = kBeam, step.beam = Pick(7);
                        if (is_trail && Pick(12) == 0)
                            step.what = kEndTrail;
                        step.count = int32_t(Pick(4)), step.burst = int32_t(Pick(3));
                        if ((step.moves = Pick(3) == 0))
                            step.place = somewhere();
                        step.at = { small(1000), small(1000), small(1000) }, step.velocity = { small(100), small(100), small(100) };
                    }
                    std::unique_ptr<Native::Emitter> own;
                    std::vector<bool> own_done, their_done;
                    uint32_t theirs = 0;
                    const auto native = [&] {
                        PutNatively(puts);
                        if (is_trail) // the last of the rules becomes the one that says what draws it
                            reinterpret_cast<ScriptObject**>(Native::Field<Native::ScriptArray>(m_machine, *finest, u"Modules").data)[last_rule] = drawn_by;
                        if (way == kLive)
                            own = EmitterFrom(of);
                        else
                        {
                            own = std::make_unique<Native::Emitter>();
                            Native::MakeEmitter(m_machine, m_engine, *own, *rule, *effect);
                            own->detail = Native::ObjectIn(m_machine, *rule, u"LODLevels", 0);
                            Native::BeginEmitter(m_machine, m_engine, *own);
                        }
                        for (const Step& step : steps)
                        {
                            if (step.moves)
                                Native::Field<Native::Matrix>(m_machine, c, u"LocalToWorld") = step.place;
                            switch (step.what)
                            {
                            case kTick: Native::TickEmitter(m_machine, m_engine, *own, step.seconds, step.stop); break;
                            case kForce: Native::ForceSpawn(m_machine, m_engine, *own, step.seconds, step.count, step.burst, step.at, step.velocity); break;
                            case kRewind: Native::RewindEmitter(*own); break;
                            case kDetail: Native::SetDetail(m_machine, *own, step.count, step.stop); break;
                            case kDone: own_done.push_back(Native::IsDone(m_machine, m_engine, *own)); break;
                            case kHalt: own->halted = step.count == 0; break;
                            case kEndTrail: Native::EndTrail(m_machine, *own); break;
                            case kBeam:
                            {
                                Native::EmitterBeams& b = own->beams;
                                const size_t to = step.beam ? size_t(step.burst) : 0;
                                const auto give = [&](auto& list, const auto& value) {
                                    if (to >= list.size())
                                        list.resize(to + 1);
                                    list[to] = value;
                                };
                                switch (step.beam)
                                {
                                case 1: give(b.sources, step.at); break;
                                case 2: give(b.source_ways, step.at); break;
                                case 3: give(b.source_strengths, step.seconds); break;
                                case 5: give(b.target_ways, step.at); break;
                                case 6: give(b.target_strengths, step.seconds); break;
                                default: give(b.targets, step.at); break;
                                }
                                break;
                            }
                            }
                        }
                    };
                    const auto original = [&]() -> uint32_t {
                        PutInOriginal(puts);
                        if (is_trail)
                            Write32(Read32(m_to_guest.at(finest) + 72) + 4 * uint32_t(last_rule), m_to_guest.at(drawn_by));
                        theirs = of;
                        const uint32_t component = m_to_guest.at(effect);
                        const auto call = [&](uint32_t object, uint32_t function, const auto& arguments) {
                            PPCContext& ctx = NewContext();
                            ctx.r3.u64 = object;
                            arguments(ctx);
                            const uint32_t failed = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), Read32(Read32(object) + function)));
                            return failed ? failed : 0u;
                        };
                        const auto vector = [](const Native::Vector& v) {
                            const uint32_t at = Allocate(16);
                            Write32(at, std::bit_cast<uint32_t>(v.x)), Write32(at + 4, std::bit_cast<uint32_t>(v.y)), Write32(at + 8, std::bit_cast<uint32_t>(v.z));
                            return at;
                        };
                        if (way == kNew)
                        {
                            if (const uint32_t failed = call(of, 284, [&](PPCContext& ctx) { ctx.r4.u64 = component; }))
                                return failed;
                            theirs = m_ctx->r3.u32;
                        }
                        for (const Step& step : steps)
                        {
                            if (step.moves)
                                for (uint32_t k = 0; k < 16; k++)
                                    Write32(component + 112 + 4 * k, std::bit_cast<uint32_t>(step.place.m[k / 4][k % 4]));
                            uint32_t failed = 0;
                            switch (step.what)
                            {
                            case kTick: failed = call(theirs, 28, [&](PPCContext& ctx) { ctx.f1.f64 = step.seconds, ctx.r5.u64 = step.stop; }); break;
                            case kForce:
                                failed = call(theirs, 116, [&](PPCContext& ctx) { ctx.f1.f64 = step.seconds, ctx.r5.u64 = uint32_t(step.count), ctx.r6.u64 = uint32_t(step.burst), ctx.r7.u64 = vector(step.at), ctx.r8.u64 = vector(step.velocity); });
                                break;
                            case kRewind: failed = call(theirs, 60, [](PPCContext&) {}); break;
                            case kDetail: failed = call(theirs, 56, [&](PPCContext& ctx) { ctx.r4.u64 = uint32_t(step.count), ctx.r5.u64 = step.stop; }); break;
                            case kDone:
                                failed = call(theirs, 124, [](PPCContext&) {});
                                their_done.push_back(m_ctx->r3.u32 != 0);
                                break;
                            case kEndTrail: failed = call(theirs, 188, [](PPCContext&) {}); break;
                            case kHalt: failed = call(theirs, 144, [&](PPCContext& ctx) { ctx.r4.u64 = step.count == 0; }); break;
                            case kBeam:
                                failed = call(theirs, step.beam ? 220 + 4 * step.beam : 216, [&](PPCContext& ctx) {
                                    const auto bits = [](float f) { return uint64_t(std::bit_cast<uint32_t>(f)); };
                                    ctx.r4.u64 = bits(step.at.x) << 32 | bits(step.at.y), ctx.r5.u64 = bits(step.at.z) << 32, ctx.r6.u64 = uint32_t(step.burst);
                                    if (step.beam % 3 == 0 && step.beam)
                                        ctx.f1.f64 = step.seconds, ctx.r5.u64 = uint32_t(step.burst);
                                });
                                break;
                            }
                            if (failed)
                                return failed;
                        }
                        return 0;
                    };
                    const auto results = [&](const Check&, const Differ& differ) {
                        const auto a = EmitterFrom(theirs);
                        seen += a->particles.size(), meshes += a->mesh ? a->particles.size() : 0;
                        CompareEmitters(*a, *own, "", differ);
                        if (their_done != own_done)
                            differ("whether it is done", "one", "another");
                    };
                    std::string why;
                    const int outcome = Both(kNames[way], std::format("{} steps of {}", steps.size(), Plain(rule->path)), c, round, why, native, original, results);
                    good[way] += outcome == 1, bad[way] += outcome == 0, left[way] += outcome < 0;
                    if (outcome < 0)
                        reasons[way][why]++;
                }
            std::printf("%llu points of trails, %llu of the older kind\n", static_cast<unsigned long long>(m_points_compared), static_cast<unsigned long long>(m_older_points));
            std::printf("%llu beams\n", static_cast<unsigned long long>(m_beams_compared));
            std::printf("%zu emitters, %zu effects, %zu live emitters; %llu particles compared, %llu of them meshes\n", rules.size(), effects.size(), live.size(), static_cast<unsigned long long>(seen), static_cast<unsigned long long>(meshes));
            m_loose_emitters = false;
            for (size_t i = 0; i < kWays; i++)
                Report(kNames[i], good[i], bad[i], left[i], reasons[i], functions, compared, untested, wrong, runs, abandoned, missing);
        }

        // Whole effects: the emitters of every Engine.ParticleSystemComponent of the memory file, and how far away each was seen last
        std::vector<std::pair<uint32_t, ScriptObject*>> m_effects;
        bool m_loose_emitters = false; // the comparison has emitters of its own, outside the effects
        void FillEffects()
        {
            for (const auto& [at, o] : m_by_address)
                if (o->type && m_program.IsA(o->type->id, m_program.Find(u"Engine.ParticleSystemComponent")) && m_to_guest.contains(o) && m_to_guest.at(o) == at)
                    m_effects.emplace_back(at, o);
            LoadEffects();
        }
        std::vector<std::unique_ptr<Native::Emitter>> EmittersFrom(uint32_t effect)
        {
            std::vector<std::unique_ptr<Native::Emitter>> all;
            for (uint32_t i = 0; i < Read32(effect + 492); i++)
            {
                const uint32_t one = Read32(Read32(effect + 488) + 4 * i);
                all.push_back(one ? EmitterFrom(one) : nullptr);
            }
            return all;
        }
        void LoadEffects()
        {
            Native::Particles& all = Native::ParticlesOf(m_engine);
            all.emitters.clear(), all.seen_from.clear();
            for (const auto& [at, o] : m_effects)
            {
                if (Read32(at + 492))
                    all.emitters[o] = EmittersFrom(at);
                if (const uint32_t drawn = Read32(at + 88))
                    all.seen_from[o] = std::bit_cast<float>(Read32(Read32(drawn + 4) + 412)); // 828AA490
            }
        }
        void CompareEffects(const std::function<void(const std::string&, const std::string&, const std::string&)>& differ)
        {
            const auto one = [&](uint32_t at, ScriptObject* o) {
                static const std::vector<std::unique_ptr<Native::Emitter>> none;
                const auto it = m_engine.particles->emitters.find(o);
                const auto& own = it == m_engine.particles->emitters.end() ? none : it->second;
                const std::string who = Plain(o->path) + ": ";
                if ((Read32(at + 88) != 0) != (o->data && Native::Inside(m_machine, *o, u"SceneInfo").Get<int32_t>(u"Dummy") != 0))
                    differ(who + "has something to draw", Read32(at + 88) ? "yes" : "no", Read32(at + 88) ? "no" : "yes");
                if (Read32(at + 492) != own.size())
                    return differ(who + "emitters", std::to_string(Read32(at + 492)), std::to_string(own.size()));
                const auto theirs = EmittersFrom(at);
                for (size_t i = 0; i < own.size(); i++)
                {
                    const std::string which = who + "emitter " + std::to_string(i) + " ";
                    if (!theirs[i] != !own[i])
                        differ(which, theirs[i] ? "there" : "not there", own[i] ? "there" : "not there");
                    else if (own[i])
                        CompareEmitters(*theirs[i], *own[i], which, differ), m_emitters_compared++;
                }
            };
            for (const auto& [at, o] : m_effects)
                one(at, o);
            for (const uint32_t at : g_new_objects)
                if (const auto it = m_to_native.find(at); it != m_to_native.end() && it->second->type && m_program.IsA(it->second->type->id, m_program.Find(u"Engine.ParticleSystemComponent")))
                    one(at, it->second);
        }
        uint64_t m_emitters_compared = 0, m_beams_compared = 0, m_points_compared = 0, m_older_points = 0;

        // What happens to an effect: several steps, one after another. And a pool that gives effects out.
        void RunEffects(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            enum Way { kEffect, kPool, kEmitter, kWays };
            static constexpr const char* kNames[] = { "effects of particles", "a pool of effects", "actors of effects" };
            uint32_t round = 0, good[kWays] = {}, bad[kWays] = {}, left[kWays] = {};
            std::map<std::string, uint32_t> reasons[kWays];
            const auto live = [&](const char16_t* cls) {
                std::vector<ScriptObject*> all;
                for (const auto& [at, o] : m_by_address)
                    if (o->type && !m_world.IsClassDefault(*o) && m_to_guest.contains(o) && m_to_guest.at(o) == at && o->path.find(u"Default__") == std::u16string::npos && m_program.IsA(o->type->id, m_program.Find(cls)))
                        all.push_back(o);
                return all;
            };
            const std::vector<ScriptObject*> effects = live(u"Engine.ParticleSystemComponent"), systems = live(u"Engine.ParticleSystem"), emitters = live(u"Engine.Emitter"), pools = live(u"Engine.EmitterPool"),
                                             meshes = live(u"Engine.SkeletalMeshComponent"), actors = live(u"Engine.Actor");
            const std::vector<ScriptObject*>* const subjects[] = { &effects, &pools, &emitters };
            m_vectors = true;
            for (uint32_t w = 0; w < kWays; w++)
                for (size_t s = 0; s < subjects[w]->size(); s++)
                    for (uint32_t i = 0; i < m_rounds * (w == kPool ? 20 : w == kEffect ? 4 : 1); i++, round++)
                    {
                        const Way way = Way(w);
                        if (round % g_parts != g_part || (m_only.size() > 8 && std::string(kNames[way]).find(m_only.substr(8)) == std::string::npos))
                            continue;
                        ScriptObject& self = *m_machine.Use((*subjects[w])[s]);
                        m_shown = bad[way] ? m_show : 0;
                        g_running = kNames[way] + std::string(" ") + Plain(self.path);
                        g_arena = kArena;
                        std::memset(GuestMemory::Base() + kArena, 0, 0x200000);
                        m_random.seed(round + g_from);
                        g_runs++;
                        std::vector<Put> puts;
                        const auto put = [&](ScriptObject& o, const char16_t* name) -> std::byte* {
                            const ObjectVariable& v = *m_machine.Use(&o)->type->by_name.at({ m_world.Names().Index(name), 0 });
                            puts.push_back({ &o, &v, std::make_unique<Block>(v) });
                            for (uint32_t k = 0; k < v.count; k++)
                                Native::CopyValue(v, puts.back().value->data + size_t(k) * v.element_size, o.data + v.offset + size_t(k) * v.element_size);
                            return puts.back().value->data;
                        };
                        const auto small = [&](float most) { return (float(Pick(20001)) / 10000.0f - 1.0f) * most; };
                        const auto any = [&](const std::vector<ScriptObject*>& all) { return all.empty() ? nullptr : all[Pick(uint32_t(all.size()))]; };
                        const auto vary_system = [&](ScriptObject& o) {
                            if (Pick(3) == 0)
                                As<bool>(put(o, u"bUseDelayRange")) = Pick(2), As<float>(put(o, u"Delay")) = float(Pick(20)) * 0.1f, As<float>(put(o, u"DelayLow")) = float(Pick(10)) * 0.1f;
                            if (Pick(3) == 0)
                                As<uint8_t>(put(o, u"LODMethod")) = uint8_t(Pick(3));
                            if (Pick(6) == 0)
                                As<float>(put(o, u"WarmupTime")) = float(Pick(30)) * 0.01f;
                            if (Pick(6) == 0)
                                As<bool>(put(o, u"bUseFixedRelativeBoundingBox")) = true;
                            if (Pick(6) == 0)
                                As<uint8_t>(put(o, u"SystemUpdateMode")) = 1;
                            if (Pick(5) == 0)
                                As<bool>(put(o, u"bOrientZAxisTowardCamera")) = true;
                            if (Pick(6) == 0)
                                As<bool>(put(o, u"bHasPhysics")) = true;
                            if (Pick(4) == 0)
                                As<float>(put(o, u"SecondsBeforeInactive")) = float(Pick(3));
                        };
                        const auto vary = [&](ScriptObject& o) {
                            if (ScriptObject* system = Native::Field<ScriptObject*>(m_machine, o, u"Template"); system && Pick(2))
                                vary_system(*system);
                            for (const char16_t* flag : { u"bAutoActivate", u"bWasCompleted", u"bSuppressSpawning", u"bWasDeactivated", u"bResetOnDetach", u"bJustAttached", u"bIsActive", u"bWarmingUp", u"bIsCachedInPool", u"bOverrideLODMethod",
                                                          u"bUpdateComponentInTick", u"bIsViewRelevanceDirty", u"bRecacheViewRelevance", u"bLODUpdatePending", u"HiddenGame", u"bCastHiddenShadow", u"bIgnoreOwnerHidden", u"bNeedsReattach", u"bNeedsUpdateTransform" })
                                if (Pick(8) == 0)
                                    As<bool>(put(o, flag)) = Pick(2) != 0;
                            if (Pick(8) == 0)
                                As<uint8_t>(put(o, u"LODMethod")) = uint8_t(Pick(3));
                            if (Pick(8) == 0)
                                As<int32_t>(put(o, u"LODLevel")) = int32_t(Pick(3)); // -1 only before it enters the world: the original reads in front of a list then
                            if (Pick(8) == 0)
                                As<uint8_t>(put(o, u"ReplayState")) = uint8_t(Pick(2));
                            if (Pick(8) == 0)
                                As<uint8_t>(put(o, u"DetailMode")) = uint8_t(Pick(4));
                            if (Pick(4) == 0)
                                As<float>(put(o, u"CustomTimeDilation")) = float(Pick(30)) * 0.1f;
                            if (Pick(6) == 0)
                                As<float>(put(o, u"WarmupTime")) = float(Pick(20)) * 0.01f;
                            if (Pick(4) == 0)
                                As<float>(put(o, u"LastRenderTime")) = Pick(2) ? 1.0e6f : 0.0f, As<float>(put(o, u"AccumTickTime")) = float(Pick(5)), As<float>(put(o, u"SecondsBeforeInactive")) = float(Pick(3));
                            if (Pick(5) == 0)
                                As<Native::Rotator>(put(o, u"Rotation")) = { int32_t(Pick(65536)), int32_t(Pick(65536)), int32_t(Pick(65536)) };
                            if (Pick(5) == 0)
                                As<Native::Vector>(put(o, u"Translation")) = { small(300), small(300), small(300) };
                            if (Pick(5) == 0)
                                As<Native::Vector>(put(o, u"OldPosition")) = { small(3000), small(3000), small(300) };
                            if (Pick(6) == 0)
                                As<float>(put(o, u"TimeSinceLastForceUpdateTransform")) = 1000.0f;
                        };
                        std::vector<ScriptObject*> subjects_now;
                        ScriptObject* emitter_effect = nullptr;
                        if (way == kEffect)
                            vary(self);
                        if (way == kEmitter)
                        {
                            emitter_effect = Native::Field<ScriptObject*>(m_machine, self, u"ParticleSystemComponent");
                            if (emitter_effect)
                                vary(*emitter_effect);
                            As<bool>(put(self, u"bPostUpdateTickGroup")) = Pick(2);
                        }
                        if (way == kPool)
                            As<int32_t>(put(self, u"MaxActiveEffects")) = int32_t(1 + Pick(4)), As<uint8_t>(put(self, u"m_SpawnStrategy")) = uint8_t(Pick(4) == 0), As<float>(put(self, u"m_TimeToShrink")) = float(Pick(10)) * 0.02f;

                        enum Doing { kTick, kActivate, kDeactivate, kTemplate, kReset, kDetail, kDetermine, kDetach, kRenew, kMove, kMeasure, kKill, kRewind, kActive, kSame, kMark, kDoings };
                        enum PoolDoing { kSpawn, kSpawnOn, kSpawnOnMesh, kTake, kGive, kTurn, kTickOne, kEmpty, kPoolDoings };
                        struct Step
                        {
                            uint32_t what = 0;
                            float seconds = 0;
                            bool flag = false, other = false;
                            int32_t number = 0;
                            ScriptObject *system = nullptr, *actor = nullptr, *mesh = nullptr;
                            ScriptName name;
                            Native::Vector at;
                            Native::Rotator turned;
                            Native::Matrix parent;
                        };
                        std::vector<Step> steps(way == kEmitter ? 1 : 1 + Pick(Pick(3) ? 4 : 12));
                        for (Step& step : steps)
                        {
                            step.what = way == kPool ? Pick(3) ? Pick(kGive) : Pick(kPoolDoings) : Pick(3) ? kTick : Pick(kDoings);
                            step.seconds = Pick(8) ? 0.01f * float(1 + Pick(6)) : float(1 + Pick(300)) * 0.01f;
                            step.flag = Pick(2), step.other = Pick(3) == 0;
                            step.number = int32_t(Pick(5)) - 1;
                            step.system = Pick(12) ? any(systems) : nullptr;
                            if (way == kPool && !steps[0].system)
                                steps[0].system = any(systems);
                            if (way == kPool && Pick(2))
                                step.system = steps[0].system;
                            step.actor = Pick(10) ? any(actors) : nullptr, step.mesh = Pick(10) ? any(meshes) : nullptr;
                            step.at = { small(3000), small(3000), small(500) }, step.turned = { int32_t(Pick(65536)), int32_t(Pick(65536)), Pick(2) ? int32_t(Pick(65536)) : 0 };
                            step.parent = Native::Matrix::FromRotationAndOrigin(step.turned, step.at);
                            if (step.system && Pick(3) == 0)
                                vary_system(*step.system);
                            ScriptObject* shape = step.mesh ? Native::Field<ScriptObject*>(m_machine, *step.mesh, u"SkeletalMesh") : nullptr;
                            if (shape)
                            {
                                m_machine.Use(shape);
                                if (step.flag)
                                {
                                    const Native::ScriptArray& sockets = Native::Field<Native::ScriptArray>(m_machine, *shape, u"Sockets");
                                    if (sockets.count)
                                        if (ScriptObject* one = reinterpret_cast<ScriptObject**>(sockets.data)[Pick(uint32_t(sockets.count))])
                                            step.name = Native::Field<ScriptName>(m_machine, *one, u"SocketName");
                                }
                                else if (const auto it = m_engine.skeletons.find(shape); it != m_engine.skeletons.end() && !it->second.bones.empty())
                                    step.name = it->second.bones[Pick(uint32_t(it->second.bones.size()))];
                            }
                        }
                        std::vector<std::string> own, theirs;
                        std::vector<ScriptObject*> own_made;
                        std::vector<uint32_t> their_made;
                        const auto native = [&] {
                            PutNatively(puts);
                            auto& m = m_machine;
                            auto& state = m_engine;
                            for (const Step& step : steps)
                            {
                                if (way == kEmitter)
                                {
                                    Native::SetEmitterTemplate(m, state, self, step.system, step.flag);
                                    continue;
                                }
                                if (way == kPool)
                                {
                                    ScriptObject* const last = own_made.empty() ? nullptr : own_made[size_t(step.number + 1) % own_made.size()];
                                    const auto made = [&](ScriptObject* c) {
                                        own.push_back(c ? "one" : "none");
                                        if (c)
                                            own_made.push_back(c);
                                    };
                                    const auto native_call = [&](const char16_t* name, const auto&... values) {
                                        const Native::ScriptFunction* f = m.FindFunction(self, m.NameFrom(name));
                                        std::vector<std::byte> block(f->type->size);
                                        size_t k = 0;
                                        ((std::memcpy(block.data() + f->parameters[k++]->offset, &values, sizeof(values))), ...);
                                        ScriptObject* result = nullptr;
                                        m.Call(self, *f, block.data(), reinterpret_cast<std::byte*>(&result));
                                        return result;
                                    };
                                    switch (step.what)
                                    {
                                    case kSpawn: made(Native::SpawnEffect(m, state, self, step.system, step.at, step.turned)); break;
                                    case kSpawnOn: made(Native::SpawnEffectOn(m, state, self, step.system, step.at, step.turned, step.actor, step.other)); break;
                                    case kSpawnOnMesh: made(step.system ? Native::SpawnEffectOnMesh(m, state, self, step.system, step.at, step.turned, step.mesh, step.name, step.flag) : nullptr); break;
                                    case kTake: made(native_call(u"GetPooledComponent", step.system, step.flag)); break;
                                    case kGive: native_call(u"ReturnToPool", last); break;
                                    case kTurn: Native::TickEffectPool(m, state, self, step.seconds); break;
                                    case kTickOne:
                                        if (last)
                                            Native::TickEffect(m, state, *last, step.seconds);
                                        break;
                                    case kEmpty: native_call(u"ClearPoolComponents"); break;
                                    }
                                    continue;
                                }
                                ScriptObject& c = self;
                                ScriptObject* const owner = Native::Field<ScriptObject*>(m, c, u"Owner");
                                switch (step.what)
                                {
                                case kTick: Native::TickEffect(m, state, c, step.seconds); break;
                                case kActivate: Native::ActivateEffect(m, state, c, step.flag); break;
                                case kDeactivate: Native::DeactivateEffect(m, state, c); break;
                                case kTemplate: Native::SetEffectTemplate(m, state, c, step.system); break;
                                case kSame: Native::SetEffectTemplate(m, state, c, Native::Field<ScriptObject*>(m, c, u"Template")); break;
                                case kReset: Native::ResetEffect(m, state, c); break;
                                case kDetail: Native::SetEffectDetail(m, state, c, step.number); break;
                                case kDetermine: own.push_back(std::to_string(Native::DetailFrom(m, state, c, step.at))); break;
                                case kDetach: Native::DetachComponent(m, state, c, step.flag); break;
                                case kRenew: Native::RenewComponent(m, state, c, owner, step.parent); break;
                                case kMove: Native::MoveComponent(m, state, c); break;
                                case kMeasure: Native::MeasureComponent(m, state, c); break;
                                case kKill: Native::KillParticles(m, state, c); break;
                                case kRewind: Native::RewindEffect(m, state, c); break;
                                case kMark: Native::MarkComponent(m, state, c, step.flag ? Native::Change::Place : Native::Change::Everything); break;
                                case kActive:
                                {
                                    const Native::ScriptFunction* f = m.FindFunction(c, m.NameFrom(u"SetActive"));
                                    std::vector<std::byte> block(f->type->size);
                                    std::memcpy(block.data(), &step.flag, 1);
                                    m.Call(c, *f, block.data(), nullptr);
                                    break;
                                }
                                }
                            }
                        };
                        const auto original = [&]() -> uint32_t {
                            PutInOriginal(puts);
                            const uint32_t at = m_to_guest.at(&self);
                            uint32_t failed = 0;
                            const auto call = [&](uint32_t function, float seconds, std::initializer_list<uint32_t> values) {
                                if (failed)
                                    return 0u;
                                PPCContext& ctx = NewContext();
                                PPCRegister* const registers[] = { &ctx.r3, &ctx.r4, &ctx.r5, &ctx.r6, &ctx.r7, &ctx.r8, &ctx.r9 };
                                size_t n = 0;
                                for (const uint32_t value : values)
                                    registers[n++]->u64 = value;
                                ctx.f1.f64 = seconds;
                                failed = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), function));
                                return failed ? 0u : m_ctx->r3.u32;
                            };
                            const auto words = [](std::initializer_list<uint32_t> values) {
                                const uint32_t to = Allocate(uint32_t(values.size() + 4) * 4);
                                uint32_t k = 0;
                                for (const uint32_t v : values)
                                    Write32(to + 4 * k++, v);
                                return to;
                            };
                            const auto bits = [](float f) { return std::bit_cast<uint32_t>(f); };
                            const auto guest = [&](ScriptObject* o) { return o ? m_to_guest.at(o) : 0u; };
                            for (const Step& step : steps)
                            {
                                const uint32_t place = words({ bits(step.at.x), bits(step.at.y), bits(step.at.z) }), turned = words({ uint32_t(step.turned.pitch), uint32_t(step.turned.yaw), uint32_t(step.turned.roll) }), system = guest(step.system);
                                if (way == kEmitter)
                                {
                                    call(0x828A65B8, 0, { at, system, step.flag });
                                    continue;
                                }
                                if (way == kPool)
                                {
                                    const uint32_t last = their_made.empty() ? 0 : their_made[size_t(step.number + 1) % their_made.size()];
                                    const auto made = [&](uint32_t c) {
                                        theirs.push_back(c ? "one" : "none");
                                        if (c)
                                            their_made.push_back(c);
                                    };
                                    switch (step.what)
                                    {
                                    case kSpawn: made(call(0x82BA0CD0, 0, { at, system, place, turned })); break;
                                    case kSpawnOn: made(call(0x82BA0D70, 0, { at, system, place, turned, guest(step.actor), step.other })); break;
                                    case kSpawnOnMesh:
                                    {
                                        const uint32_t name = Allocate(16);
                                        ScriptName given = step.name;
                                        Export(*m_machine.FindFunction(*effects[0], m_machine.NameFrom(u"KillParticlesInEmitter"))->parameters[0], reinterpret_cast<std::byte*>(&given), name);
                                        made(step.system ? call(0x82BA0FE8, 0, { at, system, place, turned, guest(step.mesh), name, step.flag }) : 0);
                                        break;
                                    }
                                    case kTake: made(call(0x826C4CD8, 0, { at, system, step.flag })); break;
                                    case kGive:
                                    {
                                        // The function that scripts call: its one argument is a local variable of the code
                                        const Native::ScriptFunction& f = *m_machine.FindFunction(self, m_machine.NameFrom(u"ReturnToPool"));
                                        const uint32_t locals = Allocate(64), code = Allocate(64);
                                        Write32(locals + Guest(*f.parameters[0]).offset, last);
                                        GuestMemory::Base()[code] = uint8_t(Native::Op::LocalVariable);
                                        Write32(code + 1, 0), Write32(code + 5, Guest(*f.parameters[0]).property);
                                        GuestMemory::Base()[code + 9] = uint8_t(Native::Op::EndOfParameters);
                                        if (!failed)
                                            failed = CallOriginal(self, f, locals, code, Allocate(16));
                                        break;
                                    }
                                    case kTurn: call(Read32(Read32(at) + 456), step.seconds, { at }); break;
                                    case kTickOne:
                                        if (last)
                                            call(0x828AAA08, step.seconds, { last });
                                        break;
                                    case kEmpty:
                                    {
                                        const uint32_t code = Allocate(16);
                                        GuestMemory::Base()[code] = uint8_t(Native::Op::EndOfParameters);
                                        if (!failed)
                                            failed = CallOriginal(self, *m_machine.FindFunction(self, m_machine.NameFrom(u"ClearPoolComponents")), Allocate(16), code, Allocate(16));
                                        break;
                                    }
                                    }
                                    continue;
                                }
                                const auto function = [&](uint32_t k) { return Read32(Read32(at) + k); };
                                const uint32_t owner = Read32(at + 76), scene = Read32(at + 72) ? Read32(at + 72) : Read32(Read32(kWorld) + 64);
                                switch (step.what)
                                {
                                case kTick: call(function(308), step.seconds, { at }); break;
                                case kActivate: call(0x828ABDE8, 0, { at, step.flag }); break;
                                case kDeactivate: call(0x828AC190, 0, { at }); break;
                                case kTemplate: call(0x828ABC20, 0, { at, system }); break;
                                case kSame: call(0x828ABC20, 0, { at, Read32(at + 480) }); break;
                                case kReset: call(0x828AC2E8, 0, { at }); break;
                                case kDetail: call(0x828AD408, 0, { at, uint32_t(step.number) }); break;
                                case kDetermine: theirs.push_back(std::to_string(int32_t(call(function(688), 0, { at, place })))); break;
                                case kDetach: call(0x824ABCD0, 0, { at, step.flag }); break;
                                case kRenew:
                                {
                                    const uint32_t matrix = (Allocate(96) + 15) & ~15u;
                                    for (uint32_t k = 0; k < 16; k++)
                                        Write32(matrix + 4 * k, bits(step.parent.m[k / 4][k % 4]));
                                    call(0x824AC0A8, 0, { at, scene, owner, matrix, 0 });
                                    break;
                                }
                                case kMove:
                                    if (Read32(at + 80) >> 31) // as every caller asks first
                                        call(function(296), 0, { at });
                                    break;
                                case kMeasure: call(function(360), 0, { at }); break;
                                case kKill: call(0x828AE5D0, 0, { at }); break;
                                case kRewind: call(function(644), 0, { at }); break;
                                case kMark: call(step.flag ? 0x824AC210 : 0x824AC150, 0, { at }); break;
                                case kActive: call(0x828AC288, 0, { at, step.flag }); break;
                                }
                            }
                            return failed;
                        };
                        const auto results = [&](const Check&, const Differ& differ) {
                            for (size_t k = 0; k < std::max(own.size(), theirs.size()); k++)
                                if (k >= own.size() || k >= theirs.size() || own[k] != theirs[k])
                                    differ("answer " + std::to_string(k), k < theirs.size() ? theirs[k] : "", k < own.size() ? own[k] : "");
                        };
                        std::string shown;
                        for (const Step& step : steps)
                            shown += std::format("{}{} ", step.what, step.flag ? "+" : "");
                        std::string why;
                        const int outcome = Both(kNames[way], shown, self, round, why, native, original, results);
                        good[way] += outcome == 1, bad[way] += outcome == 0, left[way] += outcome < 0;
                        if (outcome < 0)
                            reasons[way][why]++;
                        if (outcome == 0 && m_shown <= m_show)
                            for (const Put& p : puts)
                                std::printf("    set: %s %s = %s\n", Plain(p.object->path).c_str(), Plain(m_world.Names().Text(p.variable->name.index)).c_str(), Show(*p.variable, p.value->data).c_str());
                    }
            m_vectors = false;
            std::printf("%zu effects, %zu templates, %zu actors of effects, %zu pools; %llu emitters compared\n", effects.size(), systems.size(), emitters.size(), pools.size(), static_cast<unsigned long long>(m_emitters_compared));
            for (size_t i = 0; i < kWays; i++)
                Report(kNames[i], good[i], bad[i], left[i], reasons[i], functions, compared, untested, wrong, runs, abandoned, missing);
        }
