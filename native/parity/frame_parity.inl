        // Part of the class in script_test.cpp: a whole frame of the world, and the areas that say which parts of it are there.

        // The player goes from one place to another, most of them in such areas or at their sides.
        void RunAreas(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            ScriptObject *const player = Native::FirstPlayer(m_machine, m_engine), *const info = Native::Steps::WorldInfo(m_engine);
            ScriptObject* const pawn = player ? m_machine.Use(Native::Field<ScriptObject*>(m_machine, *player, u"Pawn")) : nullptr;
            std::vector<ScriptObject*> parts, areas;
            const ScriptArray& all = Native::Field<ScriptArray>(m_machine, *info, u"StreamingLevels");
            for (int32_t i = 0; i < all.count; i++)
                if (ScriptObject* const part = m_machine.Use(Native::Steps::At(all, i)); part && m_to_guest.contains(part))
                    parts.push_back(part);
            for (ScriptObject* const area : Native::Steps::ActorsOf(m_machine, m_engine, u"Engine.LevelStreamingVolume"))
                if (m_to_guest.contains(area) && Native::Field<ScriptObject*>(m_machine, *area, u"BrushComponent"))
                    areas.push_back(area);
            if (!pawn || parts.empty() || areas.empty())
                return;
            const uint32_t world = Read32(0x837AA1FC), info_at = m_to_guest.at(info), pawn_at = m_to_guest.at(pawn);
            const uint32_t time_at = info_at + Guest(Native::VariableOf(m_machine, *info->type, u"TimeSeconds")).offset, place_at = pawn_at + Guest(Native::VariableOf(m_machine, *pawn->type, u"Location")).offset;
            struct Step { Native::Vector place; float later; };
            uint32_t good = 0, bad = 0, left = 0;
            uint64_t inside = 0;
            std::map<std::string, uint32_t> reasons;
            for (uint32_t round = 0; round < m_rounds; round++)
            {
                m_shown = bad >= 3 ? m_show : 0, g_running = "areas", g_arena = kArena;
                m_engine.memories = Memories();
                m_random.seed(round);
                std::vector<Put> puts;
                const auto set = [&](ScriptObject& o, const char16_t* name) {
                    const ObjectVariable& v = Native::VariableOf(m_machine, *o.type, name);
                    puts.push_back({ &o, &v, std::make_unique<Block>(v) });
                    return puts.back().value->data;
                };
                As<bool>(set(*player, u"bIsUsingStreamingVolumes")) = Pick(12) != 0;
                for (ScriptObject* const area : areas)
                {
                    if (Pick(3) == 0)
                        As<bool>(set(*area, u"bDisabled")) = Pick(3) == 0;
                    if (Pick(20) == 0)
                        As<bool>(set(*area, u"bEditorPreVisOnly")) = true;
                    if (Pick(2))
                        As<uint8_t>(set(*area, u"StreamingUsage")) = uint8_t(Pick(5));
                }
                const float start = float(Pick(400)) * 0.01f;
                for (ScriptObject* const part : parts)
                {
                    for (const char16_t* const flag : { u"bShouldBeLoaded", u"bShouldBeVisible", u"bShouldBlockOnLoad" })
                        if (Pick(3) == 0)
                            As<bool>(set(*part, flag)) = Pick(2) != 0;
                    As<float>(set(*part, u"LastVolumeUnloadRequestTime")) = Pick(3) ? float(Pick(40)) * 0.1f : 0.0f;
                    As<float>(set(*part, u"MinTimeBetweenVolumeUnloadRequests")) = float(Pick(4));
                }
                const int32_t waits = Pick(6) ? 0 : int32_t(Pick(4)) - 1;
                std::vector<Step> steps;
                for (uint32_t i = 1 + Pick(4); i--;)
                {
                    const auto bounds = Native::Inside(m_machine, *Native::Field<ScriptObject*>(m_machine, *areas[Pick(uint32_t(areas.size()))], u"BrushComponent"), u"Bounds");
                    Native::Vector place = bounds.Get<Native::Vector>(u"Origin"), extent = bounds.Get<Native::Vector>(u"BoxExtent");
                    const float reach = Pick(8) ? 1.0f : 6.0f;
                    place.x += extent.x * reach * (float(Pick(201)) * 0.01f - 1.0f), place.y += extent.y * reach * (float(Pick(201)) * 0.01f - 1.0f), place.z += extent.z * (float(Pick(201)) * 0.01f - 1.0f);
                    steps.push_back({ place, float(Pick(200)) * 0.01f });
                }
                const auto native = [&] {
                    PutNatively(puts);
                    m_engine.areas_wait = waits;
                    float& time = Native::Field<float>(m_machine, *info, u"TimeSeconds");
                    time = start;
                    for (const Step& s : steps)
                    {
                        Native::Field<Native::Vector>(m_machine, *pawn, u"Location") = s.place, time += s.later;
                        for (ScriptObject* const area : areas)
                            inside += Native::IsInArea(m_machine, m_engine, *area, s.place);
                        Native::AreasDecide(m_machine, m_engine);
                    }
                };
                const auto original = [&]() -> uint32_t {
                    PutInOriginal(puts);
                    Write32(world + 668, uint32_t(waits));
                    float time = start;
                    for (const Step& s : steps)
                    {
                        time += s.later;
                        Write32(time_at, std::bit_cast<uint32_t>(time));
                        Write32(place_at, std::bit_cast<uint32_t>(s.place.x)), Write32(place_at + 4, std::bit_cast<uint32_t>(s.place.y)), Write32(place_at + 8, std::bit_cast<uint32_t>(s.place.z));
                        PPCContext& ctx = NewContext();
                        ctx.r3.u64 = world;
                        if (const uint32_t code = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), 0x8260AFF0)))
                            return code;
                    }
                    return 0;
                };
                std::string why;
                const int outcome = Both("areas", "round " + std::to_string(round) + ", " + std::to_string(steps.size()) + " places", *info, round, why, native, original, [&](const Check&, const Differ& differ) {
                    if (m_engine.areas_wait != int32_t(Read32(world + 668)))
                        differ("how long the areas wait", std::to_string(Read32(world + 668)), std::to_string(m_engine.areas_wait));
                });
                m_engine.areas_wait = 0;
                good += outcome == 1, bad += outcome == 0, left += outcome < 0;
                if (outcome < 0)
                    reasons[why]++;
            }
            if (m_list)
                std::printf("areas: %zu parts of the world, %zu areas, %llu times in one\n", parts.size(), areas.size(), static_cast<unsigned long long>(inside));
            Report("areas", good, bad, left, reasons, functions, compared, untested, wrong, runs, abandoned, missing);
        }

        // Surfaces of water of any size and place: what strikes them, how the waves go on, and when they stop and begin again.
        void RunWaters(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            std::vector<ScriptObject*> all;
            for (const auto& [c, w] : WatersThere())
                if (!c->is_template && !c->pending_kill && Native::Field<ScriptObject*>(m_machine, *const_cast<ScriptObject*>(c), u"Owner"))
                    all.push_back(const_cast<ScriptObject*>(c));
            std::ranges::sort(all, {}, [&](const ScriptObject* o) { return m_to_guest.at(o); });
            const ScriptArray& players = Native::Field<ScriptArray>(m_machine, *m_engine.engine, u"GamePlayers");
            ScriptObject* const player = players.count ? m_machine.Use(Native::Steps::At(players, 0)) : nullptr;
            if (all.empty() || !player)
                return;
            enum class Does { Tick, Strike, Make, Waves, Ripples, Look };
            struct Step { Does what; Native::Vector place; float a, b; bool once; };
            uint32_t good = 0, bad = 0, left = 0;
            uint64_t moved = 0;
            std::map<std::string, uint32_t> reasons;
            for (uint32_t round = g_from; round < g_from + m_rounds; round++)
            {
                m_shown = bad >= 3 ? m_show : 0, g_running = "water", g_arena = kArena;
                m_random.seed(round);
                ScriptObject& c = *all[Pick(uint32_t(all.size()))];
                ScriptObject& owner = *Native::Field<ScriptObject*>(m_machine, c, u"Owner");
                std::vector<Put> puts;
                const auto set = [&](ScriptObject& o, const char16_t* name) {
                    const ObjectVariable& v = Native::VariableOf(m_machine, *o.type, name);
                    puts.push_back({ &o, &v, std::make_unique<Block>(v) });
                    return puts.back().value->data;
                };
                const auto real = [&](const char16_t* name, float value) { As<float>(set(c, name)) = value; };
                const auto some = [&](float low, float high) { return low + (high - low) * float(Pick(10001)) * 1e-4f; };
                Native::Matrix at = Native::Matrix::FromRotationAndOrigin({ Pick(3) ? 0 : int32_t(Pick(65536)), int32_t(Pick(65536)), Pick(3) ? 0 : int32_t(Pick(65536)) }, { some(-5000, 5000), some(-5000, 5000), some(-500, 500) });
                const float scale = Pick(2) ? 1.0f : some(0.2f, 3.0f);
                for (size_t k = 0; k < 9; k++)
                    at.m[k / 3][k % 3] *= scale;
                As<Native::Matrix>(set(c, u"LocalToWorld")) = at;
                As<float>(set(owner, u"DrawScale")) = scale;
                As<Native::Vector>(set(owner, u"Location")) = { at.m[3][0], at.m[3][1], at.m[3][2] };
                const float width = some(20, 3000), height = some(20, 3000);
                real(u"FluidWidth", width), real(u"FluidHeight", height), real(u"GridSpacing", some(0.5f, 40)), real(u"GridSpacingLowRes", Pick(6) ? some(50, 800) : some(0, 8));
                real(u"FluidUpdateRate", Pick(8) ? some(10, 60) : some(0, 3)), real(u"FluidDamping", Pick(8) ? some(0, 5) : some(-5, 60)), real(u"FluidTravelSpeed", some(0, 1));
                real(u"DeactivationDistance", some(1, 3000)), real(u"DeactivationTimer", some(0, 1)), real(u"DetailSize", some(50, 500));
                As<int32_t>(set(c, u"SimulationQuadsX")) = 1 + int32_t(Pick(90)), As<int32_t>(set(c, u"SimulationQuadsY")) = 1 + int32_t(Pick(90));
                const auto yes = [&](const char16_t* name, bool value) { As<bool>(set(c, name)) = value; };
                yes(u"EnableSimulation", Pick(10) != 0), yes(u"EnableDetail", Pick(10) == 0), yes(u"bPause", Pick(12) == 0), yes(u"bShowFluidSimulation", Pick(8) != 0);
                yes(u"bTestRipple", Pick(3) == 0), yes(u"bTestRippleCenterOnDetail", Pick(2) != 0);
                real(u"TestRippleFrequency", Pick(3) ? some(0.01f, 0.3f) : 0.0f), real(u"TestRippleSpeed", some(0, 9)), real(u"TestRippleRadius", some(5, 60));
                if (Pick(4) == 0)
                    As<ScriptObject*>(set(c, Pick(2) ? u"TargetSimulation" : u"TargetDetail")) = &owner;
                if (Pick(12) == 0)
                    As<int32_t>(set(*m_engine.engine, u"MaxFluidNumVerts")) = 100 + int32_t(Pick(3000));
                const auto near_it = [&](float times) {
                    const float x = some(-0.5f, 0.5f) * width * times, y = some(-0.5f, 0.5f) * height * times, z = some(-60, 60);
                    const auto along = [&](size_t k) { return x * at.m[0][k] + y * at.m[1][k] + z * at.m[2][k] + at.m[3][k]; };
                    return Native::Vector{ along(0), along(1), along(2) };
                };
                As<Native::Vector>(set(*player, u"LastViewLocation")) = near_it(Pick(4) ? 1.0f : 6.0f);
                std::vector<Step> steps;
                if (Pick(20))
                    steps.push_back({ Does::Make, {}, 0, 0, Pick(6) != 0 });
                for (uint32_t i = 2 + Pick(14); i--;)
                {
                    const uint32_t which = Pick(12);
                    if (which < 5)
                        steps.push_back({ Does::Strike, near_it(Pick(6) ? 0.9f : 1.6f), some(-30, 30), some(2, 120), Pick(2) != 0 });
                    else if (which < 11)
                        steps.push_back({ Does::Tick, {}, Pick(12) ? some(0.001f, 0.1f) : some(0, 0.5f), 0, false });
                    else
                        steps.push_back({ std::array{ Does::Waves, Does::Ripples, Does::Look, Does::Make }[Pick(4)], near_it(1.5f), 0, 0, Pick(2) != 0 });
                }
                const auto native = [&] {
                    PutNatively(puts);
                    Native::Field<Native::MeshBounds>(m_machine, c, u"Bounds") = Native::MeasureWater(m_machine, c);
                    for (const Step& s : steps)
                        switch (s.what)
                        {
                        case Does::Tick: Native::TickWater(m_machine, m_engine, c, s.a); break;
                        case Does::Strike: Native::StrikeWater(m_machine, m_engine, c, s.place, s.a, s.b, s.once); break;
                        case Does::Make: Native::MakeWater(m_machine, m_engine, c, s.once); break;
                        case Does::Waves: Native::PlaceWaves(m_machine, m_engine, c, s.place); break;
                        case Does::Ripples: Native::PlaceRipples(m_machine, m_engine, c, s.place); break;
                        case Does::Look: Native::Field<Native::Vector>(m_machine, *player, u"LastViewLocation") = s.place; break;
                        }
                    for (const float h : m_engine.waters.at(&c)->heights[0])
                        moved += h != 0.0f;
                };
                const auto original = [&]() -> uint32_t {
                    PutInOriginal(puts);
                    Write32(0x837A963C, 0); // what the renderer is to do is done at once
                    const WavesOnly waves;
                    const uint32_t self = m_to_guest.at(&c), eye = m_to_guest.at(player) + Guest(Native::VariableOf(m_machine, *player->type, u"LastViewLocation")).offset;
                    const auto run = [&](uint32_t function, const Step& s) {
                        const auto bits = [](float v) { return uint64_t(std::bit_cast<uint32_t>(v)); };
                        PPCContext& ctx = NewContext();
                        ctx.r3.u64 = self, ctx.r4.u64 = bits(s.place.x) << 32 | bits(s.place.y), ctx.r5.u64 = bits(s.place.z) << 32;
                        ctx.f1.f64 = double(s.a), ctx.f2.f64 = double(s.b), ctx.r8.u64 = s.once;
                        if (function == 0x828F0E60)
                            ctx.r4.u64 = s.once;
                        return RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), function));
                    };
                    if (const uint32_t code = run(0x828F07C0, {}))
                        return code;
                    for (const Step& s : steps)
                    {
                        if (s.what == Does::Look)
                        {
                            Write32(eye, std::bit_cast<uint32_t>(s.place.x)), Write32(eye + 4, std::bit_cast<uint32_t>(s.place.y)), Write32(eye + 8, std::bit_cast<uint32_t>(s.place.z));
                            continue;
                        }
                        if (const uint32_t code = run(s.what == Does::Tick ? 0x828F1380 : s.what == Does::Strike ? 0x828F17D0 : s.what == Does::Make ? 0x828F0E60 : s.what == Does::Waves ? 0x828F1E38 : 0x828F1C10, s))
                            return code;
                    }
                    return 0;
                };
                std::string why;
                const int outcome = Both("water", "round " + std::to_string(round) + ", " + std::to_string(steps.size()) + " steps", c, round, why, native, original, [&](const Check&, const Differ& differ) { CompareWaters(differ); });
                good += outcome == 1, bad += outcome == 0, left += outcome < 0;
                if (outcome < 0)
                    reasons[why]++;
            }
            if (m_list)
                std::printf("water: %zu surfaces, %llu points that moved\n", all.size(), static_cast<unsigned long long>(moved));
            Report("water", good, bad, left, reasons, functions, compared, untested, wrong, runs, abandoned, missing);
        }

        // What hangs on a mesh whose bones are where its bodies are, is lit there or measures them: as far apart as they are.
        void LedToo(ScriptObject& mesh, float apart, bool lies)
        {
            for (ScriptObject* const place : m_live[m_program.Find(u"SHGame.SHSocketRTimeData")])
                if (lies)
                    m_led[place] = apart;
            ScriptObject* const body = Native::Field<ScriptObject*>(m_machine, mesh, u"Owner");
            const auto is = [&](ScriptObject& o, const char16_t* cls) { return m_program.IsA(o.type->id, m_program.Find(cls)); };
            for (const auto& [address, o] : m_by_address)
            {
                if (!body || !o->type || !(is(*o, u"Engine.PrimitiveComponent") || is(*o, u"Engine.LightComponent") || is(*o, u"Engine.LightEnvironmentComponent") || is(*o, u"Engine.SkelControlBase") || is(*o, u"SHGame.SHPawnDamageModel") || is(*o, u"SHGame.AnimStateSlide")))
                    continue;
                ScriptObject* whose = o;
                while (whose && whose->type && !is(*whose, u"Engine.Actor"))
                {
                    ScriptObject* const owner = is(*whose, u"Engine.ActorComponent") ? Native::Field<ScriptObject*>(m_machine, *m_machine.Use(whose), u"Owner") : nullptr;
                    whose = owner ? owner : Native::Field<ScriptObject*>(m_machine, *m_machine.Use(whose), u"Outer");
                }
                if (!whose || !whose->type)
                    continue;
                bool there = Native::Field<ScriptObject*>(m_machine, *m_machine.Use(whose), u"Instigator") == body;
                for (ScriptObject* on = whose; on && !there; on = Native::Field<ScriptObject*>(m_machine, *m_machine.Use(on), u"Base"))
                    there = on == body;
                if (there)
                    m_led.try_emplace(o, apart);
            }
        }

        // Whole frames, with a few of the actors: the clocks, the level scripts, the five groups, the players' keys and cameras, and what is put in order.
        void RunWorldFrames(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            constexpr uint32_t kLights = 0x837D4944, kOthers = 0x837C55F8, kLoads = 0x837BEB68, kPurges = 0x837A9134; // -31876:22008, -31876:-5272, -31877:-28364
            ScriptObject* const info = Native::Steps::WorldInfo(m_engine);
            ScriptObject* const player = Native::FirstPlayer(m_machine, m_engine);
            std::vector<ScriptObject*> all;
            for (const Native::Level& level : m_levels)
                for (ScriptObject* const actor : level.with_tick)
                    if (actor && actor->type && m_to_guest.contains(actor))
                        all.push_back(actor);
            if (!player || all.empty())
                return;
            ScriptObject* const who = Native::Field<ScriptObject*>(m_machine, *player, u"PlayerReplicationInfo");
            const uint32_t world = Read32(0x837AA1FC);
            const bool ticked = Read32(world + 328) != 0;
            uint32_t good = 0, bad = 0, left = 0, waited = 0;
            std::map<std::string, uint32_t> reasons;
            for (uint32_t round = g_from; round < g_from + m_rounds; round++)
            {
                m_shown = bad >= 3 ? m_show : 0, g_running = "world-frames", g_arena = kArena;
                m_engine.memories = Memories();
                m_random.seed(round);
                std::vector<Put> puts;
                const auto set = [&](ScriptObject& o, const char16_t* name) {
                    const ObjectVariable& v = Native::VariableOf(m_machine, *o.type, name);
                    puts.push_back({ &o, &v, std::make_unique<Block>(v) });
                    return puts.back().value->data;
                };
                std::vector<ScriptObject*> some = all;
                std::shuffle(some.begin(), some.end(), m_random);
                if (Pick(6))
                    some.resize(std::min<size_t>(some.size(), 1 + Pick(8)));
                if (Pick(2) && std::ranges::find(some, player) == some.end())
                    some.push_back(player);
                if (Pick(3))
                    As<ScriptObject*>(set(*player, u"m_BrainWrapper")) = nullptr; // the rest of a frame, without the thoughts of a character
                for (ScriptObject* const actor : some)
                {
                    if (Pick(4) == 0)
                        As<uint8_t>(set(*actor, u"TickGroup")) = uint8_t(Pick(5));
                    if (Pick(8) == 0)
                        As<bool>(set(*actor, u"bAlwaysTick")) = true;
                }
                const float now = Native::Field<float>(m_machine, *info, u"TimeSeconds"), real = Native::Field<float>(m_machine, *info, u"RealTimeSeconds");
                const bool waits = Pick(4) == 0 && who;
                if (waits)
                    As<ScriptObject*>(set(*info, u"Pauser")) = who, As<float>(set(*info, u"PauseDelay")) = now - 1.0f;
                if (Pick(3) == 0)
                    As<float>(set(*info, u"RealTimeToUnPause")) = real + float(Pick(3)) - 1.0f;
                float dilation = Native::Field<float>(m_machine, *info, u"TimeDilation");
                if (Pick(3) == 0)
                    As<float>(set(*info, u"TimeDilation")) = dilation = 0.25f * float(Pick(9));
                const bool with_players = Pick(10) == 0;
                if (with_players)
                    As<bool>(set(*info, u"bPlayersOnlyPending")) = true;
                const float seconds = Pick(10) ? 0.001f * float(1 + Pick(60)) : float(Pick(3)) * 0.3f;
                const bool with_graphs = Pick(2) != 0, asked = Pick(8) == 0, loads = Pick(8) == 0;
                const float unclean = Pick(4) ? float(Pick(30)) : 1000.0f;
                const uint32_t frames = with_players ? 1 : 1 + Pick(3), seen = std::min(Read32(kLights + 20), uint32_t(Pick(50)));
                waited += waits;
                // PhysX and Jolt are a rounding apart far from the middle of the world, as for `frame:`. That shows in meshes that lie or fall as their bodies do, in those of
                // which a few bones are always where their bodies are, and in what hangs on them or is lit there; the bodies themselves may be 0.02 apart
                for (ScriptObject* const mesh : m_live[m_program.Find(u"Engine.SkeletalMeshComponent")])
                {
                    if (!mesh || !Native::Field<ScriptObject*>(m_machine, *m_machine.Use(mesh), u"PhysicsAssetInstance"))
                        continue;
                    const bool lies = Native::Field<float>(m_machine, *mesh, u"PhysicsWeight") > 0.0f;
                    if (!lies && !Native::Field<bool>(m_machine, *mesh, u"bEnableFullAnimWeightBodies"))
                        continue;
                    const float apart = lies ? 5e-3f : std::max(1e-2f, HairStep(*mesh)); // four of the smallest steps there; Murphy's jacket in mon is three away
                    m_led.try_emplace(mesh, apart), m_led_time = 0.25f * std::clamp(seconds * dilation, 0.0005f, 0.4f);
                    LedToo(*mesh, apart, lies);
                }
                std::vector<int> cleaned;
                const auto native = [&] {
                    PutNatively(puts);
                    for (Native::Level& level : m_engine.levels)
                        level.with_tick.clear();
                    m_engine.levels[0].with_tick = some;
                    if (!with_graphs)
                        m_engine.levels[0].graphs.clear();
                    m_engine.ticked = ticked, m_engine.tick_group = 4, m_engine.areas_wait = int32_t(Read32(world + 668));
                    m_engine.light_environments.clear(), m_engine.light_environments_seen = int32_t(seen);
                    for (uint32_t i = 0; i < Read32(kLights + 12); i++)
                        m_engine.light_environments.push_back(ObjectFrom(Read32(kLights + 8) + 4 * i));
                    m_engine.unclean = unclean, m_engine.clear_up = asked;
                    m_engine.loads = [&] { return loads; };
                    m_engine.clean = [&](bool whole) { cleaned.push_back(whole); };
                    m_engine.move_bodies = [](float) {};
                    for (uint32_t i = 0; i < frames; i++)
                        Native::TickWorld(m_machine, m_engine, seconds);
                };
                const auto original = [&]() -> uint32_t {
                    PutInOriginal(puts);
                    for (uint32_t k = 0; k < Read32(world + 72); k++)
                        Write32(Read32(Read32(world + 68) + 4 * k) + 588, 0);
                    const uint32_t level = Read32(Read32(world + 68)), list = Allocate(uint32_t(4 * some.size()) + 256);
                    Write32(level + 584, list), Write32(level + 588, uint32_t(some.size())), Write32(level + 592, uint32_t(some.size()) + 64);
                    for (size_t k = 0; k < some.size(); k++)
                        Write32(list + uint32_t(4 * k), m_to_guest.at(some[k]));
                    if (!with_graphs)
                        Write32(Read32(world + 88) + 164, 0);
                    const uint32_t others = Allocate(256); // without the platform's services
                    uint32_t count = 0;
                    for (uint32_t i = 0; i < Read32(kOthers + 4); i++)
                        if (const uint32_t one = Read32(Read32(kOthers) + 4 * i), turn = Read32(Read32(one) + 4); turn != 0x829E65D8 && turn != 0x829E2CD8)
                            Write32(others + 4 * count++, one);
                    Write32(kOthers, others), Write32(kOthers + 4, count);
                    Write32(kLights + 20, seen);
                    Write32(world + 400, std::bit_cast<uint32_t>(unclean)), Write32(world + 404, asked), Write32(world + 408, 0);
                    Write32(kLoads + 4, loads), Write32(kPurges, 0);
                    g_cleaned.clear(), g_frame_only = true;
                    const struct Ended { ~Ended() { g_frame_only = false; } } ended;
                    const WavesOnly waves;
                    for (uint32_t i = 0; i < frames; i++)
                    {
                        PPCContext& ctx = NewContext();
                        ctx.r3.u64 = world, ctx.r4.u64 = 2, ctx.f1.f64 = double(seconds);
                        if (const uint32_t code = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), 0x8260B890)))
                            return code;
                    }
                    return 0;
                };
                std::string why;
                const int outcome = Both("world-frames", "round " + std::to_string(round) + ", " + std::to_string(some.size()) + " actors", *info, round, why, native, original, [&](const Check&, const Differ& differ) {
                    const auto same = [&](const char* what, uint32_t theirs, uint32_t ours) {
                        if (theirs != ours)
                            differ(what, std::to_string(theirs), std::to_string(ours));
                    };
                    same("whose turn it is", Read32(world + 328), m_engine.ticked), same("the areas' time", Read32(world + 668), uint32_t(m_engine.areas_wait));
                    same("since it was cleaned", Read32(world + 400), std::bit_cast<uint32_t>(m_engine.unclean)), same("whether to clean", Read32(world + 404), m_engine.clear_up);
                    same("light environments", Read32(kLights + 12), uint32_t(m_engine.light_environments.size())), same("those that looked", Read32(kLights + 20), uint32_t(m_engine.light_environments_seen));
                    CompareWaters(differ);
                    if (const float now = std::bit_cast<float>(Read32(0x837D7720)); m_engine.map_time && now != *m_engine.map_time)
                        differ("since the map was up to date", std::to_string(now), std::to_string(*m_engine.map_time));
                    same("how often it was cleaned", uint32_t(g_cleaned.size()), uint32_t(cleaned.size()));
                    for (size_t i = 0; i < std::min(g_cleaned.size(), cleaned.size()); i++)
                        same("whether all of it", g_cleaned[i] != 0, uint32_t(cleaned[i]));
                });
                m_led.clear(), m_engine.effects_to_show.clear();
                m_engine.areas_wait = 0, m_engine.ticked = ticked, m_engine.unclean = 0, m_engine.clear_up = false, m_engine.loads = {}, m_engine.clean = {}, m_engine.move_bodies = {};
                m_engine.light_environments.clear(), m_engine.light_environments_seen = 0;
                m_engine.ticking = m_engine.ticked_late = false, m_engine.tick_group = 0, m_engine.made_meanwhile.clear();
                m_engine.levels = m_levels;
                for (auto& later : m_engine.later)
                    later = {};
                good += outcome == 1, bad += outcome == 0, left += outcome < 0;
                if (outcome < 0)
                    reasons[why]++;
            }
            if (m_list)
                std::printf("world-frames: %zu actors, %u waited\n", all.size(), waited);
            Report("world-frames", good, bad, left, reasons, functions, compared, untested, wrong, runs, abandoned, missing);
        }

        // The turns of a few kinds of actors that are seldom in a frame (functions 456 and 380), and how the components of some are renewed (function 792).
        void RunSeldomTurns(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            ScriptObject* const info = Native::Steps::WorldInfo(m_engine);
            const auto all_of = [&](const char16_t* cls) {
                std::vector<ScriptObject*> all;
                for (ScriptObject* const o : m_live[m_program.Find(cls)])
                    if (o && o->type && m_to_guest.contains(o) && !o->is_template && !o->pending_kill)
                        all.push_back(o);
                return all;
            };
            const std::vector<ScriptObject*> decals = all_of(u"Engine.DecalComponent"), sounds = all_of(u"Engine.AudioComponent"), meshes = all_of(u"Engine.SkeletalMeshComponent"), everybody = all_of(u"Engine.Actor"), pawns = all_of(u"Engine.Pawn");
            const auto any = [&](const std::vector<ScriptObject*>& all) { return all.empty() ? nullptr : all[Pick(uint32_t(all.size()))]; };
            for (const auto& [cls, renews] : { std::pair{ u"SHGame.SHPawnFootStepsManager", false }, { u"Engine.FluidSurfaceActor", false }, { u"OurGameFramework.EmitterSound", false }, { u"SHGame.PlayerSkeletalMeshActor", false },
                                               { u"Engine.AmbientSound", true }, { u"Engine.ReverbVolume", true }, { u"Engine.PostProcessVolume", true }, { u"Engine.NavigationPoint", true }, { u"Engine.StaticLightCollectionActor", true }, { u"Engine.Terrain", true } })
            {
                const std::vector<ScriptObject*> selves = all_of(cls);
                if (selves.empty())
                    continue;
                const std::string which = Plain(cls);
                const bool whole = which.ends_with("EmitterSound") || which.ends_with("PlayerSkeletalMeshActor"); // the whole turn is one of their own (function 380)
                const std::string title = (renews ? "components of " : whole ? "turn of " : "special turn of ") + which;
                uint32_t good = 0, bad = 0, left = 0;
                std::map<std::string, uint32_t> reasons;
                for (uint32_t round = g_from; round < g_from + m_rounds; round++)
                {
                    m_shown = bad >= 3 ? m_show : 0, g_running = title, g_arena = kArena;
                    m_random.seed(round);
                    ScriptObject& self = *any(selves);
                    std::vector<Put> puts;
                    const auto set = [&](ScriptObject& o, const char16_t* name) {
                        const ObjectVariable& v = Native::VariableOf(m_machine, *o.type, name);
                        puts.push_back({ &o, &v, std::make_unique<Block>(v) });
                        return puts.back().value->data;
                    };
                    const auto flag = [&](ScriptObject& o, const char16_t* name, uint32_t one_in) { As<bool>(set(o, name)) = Pick(one_in) == 0; };
                    const auto number = [&](ScriptObject& o, const char16_t* name, float to) { As<float>(set(o, name)) = to; };
                    const auto length = [&](const char16_t* name, int32_t count) -> std::pair<const ObjectVariable&, ScriptArray&> {
                        const ObjectVariable& v = Native::VariableOf(m_machine, *self.type, name);
                        ScriptArray& a = As<ScriptArray>(set(self, name));
                        if (count)
                            Native::InsertInArray(*v.element, a, 0, count);
                        return { *v.element, a };
                    };
                    const float now = 10.0f + float(Pick(1000)) * 0.01f, seconds = float(1 + Pick(60)) * 0.01f;
                    number(*info, u"TimeSeconds", now);
                    if (which.ends_with("FootStepsManager"))
                    {
                        const auto [of_wet, wet] = length(u"m_WetPawns", int32_t(Pick(4)));
                        for (int32_t i = 0; i < wet.count; i++)
                            reinterpret_cast<ScriptObject**>(wet.data)[i] = Pick(3) ? any(pawns) : nullptr;
                        const auto [of_steps, steps] = length(u"m_FootStepRecords", int32_t(Pick(5)));
                        for (int32_t i = 0; i < steps.count; i++)
                        {
                            const Native::Members one(m_machine, *of_steps.structure, steps.data + size_t(i) * of_steps.element_size);
                            one.Get<int32_t>(u"m_Steps") = int32_t(Pick(13)), one.Get<ScriptObject*>(u"m_Mesh") = Pick(4) ? any(meshes) : nullptr;
                        }
                        const auto [of_splashes, splashes] = length(u"m_Splashes", decals.empty() ? 0 : int32_t(Pick(4)));
                        for (int32_t i = 0; i < splashes.count; i++)
                        {
                            const Native::Members one(m_machine, *of_splashes.structure, splashes.data + size_t(i) * of_splashes.element_size);
                            const uint32_t from = Pick(uint32_t(decals.size()));
                            ScriptObject& mark = *decals[(from + size_t(i)) % decals.size()];
                            const bool puddle = Pick(3) == 0;
                            one.Get<int32_t>(u"m_Flags") = int32_t(Pick(2) * 2 + puddle), one.Get<ScriptObject*>(u"m_Decal") = puddle && Pick(4) == 0 ? nullptr : &mark, one.Get<float>(u"m_RemainingTime") = float(Pick(40)) * 0.02f;
                            number(mark, u"LastRenderTime", now - float(Pick(50)) * 0.1f);
                        }
                        const auto [of_sounds, playing] = length(u"m_Sounds", sounds.empty() ? 0 : int32_t(Pick(4)));
                        const uint32_t first = sounds.empty() ? 0 : Pick(uint32_t(sounds.size()));
                        std::vector<ScriptObject*> own;
                        for (int32_t i = 0; i < playing.count; i++)
                        {
                            ScriptObject* const sound = sounds[(first + size_t(i)) % sounds.size()];
                            reinterpret_cast<ScriptObject**>(playing.data)[i] = sound;
                            flag(*sound, u"bFinished", 2);
                            if (Pick(4))
                                own.push_back(sound), As<ScriptObject*>(set(*sound, u"Owner")) = &self, As<bool>(set(*sound, u"bAttached")) = false;
                        }
                        const auto [of_parts, parts] = length(u"Components", int32_t(own.size()));
                        std::copy(own.begin(), own.end(), reinterpret_cast<ScriptObject**>(parts.data));
                    }
                    else if (which.ends_with("FluidSurfaceActor"))
                    {
                        const auto [of_touching, touching] = length(u"Touching", int32_t(Pick(6)));
                        for (int32_t i = 0; i < touching.count; i++)
                            if (ScriptObject* const o = reinterpret_cast<ScriptObject**>(touching.data)[i] = Pick(8) ? any(everybody) : nullptr)
                            {
                                As<bool>(set(*o, u"bAllowFluidSurfaceInteraction")) = Pick(5) != 0;
                                if (Pick(6))
                                    As<Native::Vector>(set(*o, u"Velocity")) = { float(Pick(300)) - 150.0f, float(Pick(300)) - 150.0f, float(Pick(3)) };
                            }
                    }
                    else if (which.ends_with("EmitterSound"))
                    {
                        flag(self, u"bEmitterSoundON", 1 + Pick(2)), flag(self, u"bRestartParticle", 3), flag(self, u"bSoundPlaying", 2);
                        number(self, u"LoopInterval", Pick(2) ? float(Pick(20)) * 0.1f : 0.0f), number(self, u"CurrentTime", float(Pick(30)) * 0.02f), As<uint8_t>(set(self, u"LoopType")) = uint8_t(Pick(4));
                        if (ScriptObject* const sound = Native::Field<ScriptObject*>(m_machine, self, u"Sound"))
                            flag(*sound, u"bFinished", 2), flag(*sound, u"bWasPlaying", 2);
                    }
                    else if (which.ends_with("PlayerSkeletalMeshActor"))
                    {
                        As<bool>(set(self, u"bActive")) = Pick(6) != 0;
                        for (const char16_t* const name : { u"bCopyLocationToPlayer", u"bCopyRotationToPlayer", u"bUseDynamicLightEnvironmentSwitch", u"bUserEvironmentSettings" })
                            flag(self, name, 2);
                        As<Native::Rotator>(set(self, u"Rotation")) = { 0, int32_t(Pick(65536)), 0 };
                    }
                    else if (which.ends_with("AmbientSound"))
                    {
                        flag(self, u"bAutoPlay", 2);
                        if (ScriptObject* const sound = Native::Field<ScriptObject*>(m_machine, self, u"AudioComponent"))
                            flag(*sound, u"bWasPlaying", 2);
                    }
                    else if (which.ends_with("Volume")) // in any order, or not at all
                    {
                        std::vector<ScriptObject*> order = selves;
                        std::shuffle(order.begin(), order.end(), m_random);
                        const size_t known = Pick(uint32_t(order.size() + 1));
                        std::vector<float> all;
                        for (size_t i = 0; i < order.size(); i++)
                            all.push_back(float(Pick(5)));
                        std::sort(all.begin(), all.begin() + ptrdiff_t(known), std::greater{});
                        for (size_t i = 0; i < order.size(); i++)
                            number(*order[i], u"Priority", all[i]), As<ScriptObject*>(set(*order[i], u"NextLowerPriorityVolume")) = i + 1 < known ? order[i + 1] : nullptr;
                        As<ScriptObject*>(set(*info, which == "Engine.ReverbVolume" ? u"HighestPriorityReverbVolume" : u"HighestPriorityPostProcessVolume")) = known ? order[0] : nullptr;
                    }
                    if (renews)
                        for (const char16_t* const name : { u"Components", u"TerrainComponents" })
                            if (self.type->by_name.contains({ m_world.Names().Index(name), 0 }))
                            {
                                const ScriptArray& parts = Native::Field<ScriptArray>(m_machine, self, name);
                                for (int32_t i = 0; i < parts.count; i++)
                                    if (ScriptObject* const part = reinterpret_cast<ScriptObject**>(parts.data)[i]; part && Native::Field<bool>(m_machine, *part, u"bAttached") && Pick(3) == 0)
                                        As<bool>(set(*part, u"bNeedsUpdateTransform")) = true;
                            }

                    const auto native = [&] {
                        PutNatively(puts);
                        if (renews)
                            Native::UpdateActorComponents(m_machine, m_engine, self);
                        else if (whole)
                            Native::TickActor(m_machine, m_engine, self, seconds);
                        else
                            Native::TickSpecial(m_machine, m_engine, self, seconds);
                    };
                    const auto original = [&]() -> uint32_t {
                        PutInOriginal(puts);
                        for (const Put& p : puts) // the original makes these shorter, so they must be its own
                            if (p.object == &self && p.variable->type == VariableType::Array)
                            {
                                const uint32_t at = m_to_guest.at(&self) + Guest(*p.variable).offset, from = Read32(at), count = Read32(at + 4), size = Guest(*p.variable->element).element_size;
                                if (!count)
                                    continue;
                                Write32(at, 0), Write32(at + 8, count);
                                PPCContext& ctx = NewContext();
                                ctx.r3.u64 = at, ctx.r4.u64 = count, ctx.r5.u64 = size;
                                if (const uint32_t code = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), 0x8230EDA0)))
                                    return code;
                                std::memcpy(GuestMemory::Base() + Read32(at), GuestMemory::Base() + from, size_t(count) * size);
                            }
                        PPCContext& ctx = NewContext();
                        const uint32_t at = m_to_guest.at(&self);
                        ctx.r3.u64 = at, ctx.f1.f64 = double(seconds), ctx.r4.u64 = 0, ctx.r5.u64 = renews ? 0 : 2;
                        const WavesOnly waves;
                        return RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), Read32(Read32(at) + (renews ? 792 : whole ? 380 : 456))));
                    };
                    std::string why;
                    const int outcome = Both(title.c_str(), "round " + std::to_string(round), self, round, why, native, original, [&](const Check&, const Differ& differ) {
                        CompareWaters(differ);
                    });
                    m_engine.effects_to_show.clear();
                    good += outcome == 1, bad += outcome == 0, left += outcome < 0;
                    if (outcome < 0)
                        reasons[why]++;
                }
                Report(title.c_str(), good, bad, left, reasons, functions, compared, untested, wrong, runs, abandoned, missing);
            }
        }
