// Part of ParityTest (script_test.cpp): police cars that look for the player. None of the snapshots has one, so the values that their class begins with are used, with a
// mesh, noises, films and things to run into of the level.

        void RunPoliceCars(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            ScriptObject* const controller = Native::FirstPlayer(m_machine, m_engine);
            ScriptObject* const player = controller ? m_machine.Use(Native::Field<ScriptObject*>(m_machine, *controller, u"Pawn")) : nullptr;
            const auto living = [&](const char16_t* cls, const std::function<bool(ScriptObject&)>& fits) {
                std::vector<ScriptObject*> all;
                for (ScriptObject* const o : m_live[m_program.Find(cls)])
                    if (o && m_to_guest.contains(o) && fits(*m_machine.Use(o)))
                        all.push_back(o);
                return all;
            };
            const auto any_at_all = [](ScriptObject&) { return true; };
            const std::vector<ScriptObject*> meshes = living(u"Engine.SkeletalMeshComponent", [&](ScriptObject& o) { return Native::Field<ScriptObject*>(m_machine, o, u"SkeletalMesh") && Native::Field<bool>(m_machine, o, u"bAttached"); });
            const std::vector<ScriptObject*> ways = living(u"Engine.StaticMeshComponent", [&](ScriptObject& o) { return Native::Field<bool>(m_machine, o, u"bAttached") && Native::Field<bool>(m_machine, o, u"CollideActors"); });
            const std::vector<ScriptObject*> films = living(u"Engine.SeqAct_Interp", any_at_all), datas = living(u"Engine.InterpData", any_at_all), paints = living(u"Engine.MaterialInstanceConstant", any_at_all);
            const std::vector<ScriptObject*> graphs = living(u"Engine.Sequence", any_at_all);
            std::vector<ScriptObject*> holders;
            for (const ScriptObject* o : SocketHolders())
                if (!SocketEffectsOf(m_to_guest.at(o)).empty())
                    holders.push_back(m_by_address.at(m_to_guest.at(o)));
            if (!player || meshes.empty() || ways.empty() || films.empty() || datas.empty() || paints.empty() || graphs.empty() || holders.empty())
                return;
            GiveNames({ u"Driving", u"Idling", u"Siren", u"codeDissolveRatio" });
            ScriptObject& me = *m_machine.Use(m_machine.DefaultObject(Native::Persons::ClassObject(m_machine, m_program.Find(u"SHGame.SHPoliceCarBase"))));
            ScriptObject& event = *m_machine.Use(m_machine.DefaultObject(Native::Persons::ClassObject(m_machine, m_program.Find(u"SHGame.SeqEvent_PoliceCar_PlayerLocked"))));
            enum What { kTurns, kMeets, kPrepares, kInFilm, kLeavesFilm, kWhats };
            constexpr const char* kTitles[] = { "police cars: turns", "police cars: whom they hit", "police cars: preparations", "police cars: a film begins", "police cars: a film ends" };
            for (int what = 0; what < kWhats; what++)
            {
                const char* const title = kTitles[what];
                uint32_t good = 0, bad = 0, left = 0;
                uint64_t locked = 0, struck = 0, faded = 0;
                std::map<std::string, uint32_t> reasons;
                for (uint32_t round = g_from; round < g_from + (what == kTurns ? m_rounds : (m_rounds + 3) / 4); round++)
                {
                    m_shown = bad >= 3 ? m_show : 0, g_running = title, g_arena = kArena;
                    m_random.seed(round);
                    m_engine.memories = Memories();
                    std::vector<Put> puts;
                    const auto set = [&](ScriptObject& o, const char16_t* name) -> std::byte* {
                        const ObjectVariable& v = Native::VariableOf(m_machine, *o.type, name);
                        puts.push_back({ &o, &v, std::make_unique<Block>(v) });
                        Native::CopyValue(v, puts.back().value->data, o.data + v.offset);
                        return puts.back().value->data;
                    };
                    const auto some = [&](float low, float high) { return low + (high - low) * float(Pick(10001)) * 1e-4f; };
                    const auto any = [&](const std::vector<ScriptObject*>& all) { return m_machine.Use(all[Pick(uint32_t(all.size()))]); };
                    ScriptObject &mesh = *any(meshes), &holder = *any(holders), &film = *any(films);
                    const Native::Vector at = Native::Field<Native::Vector>(m_machine, *player, u"Location");
                    // What it is made of
                    As<ScriptObject*>(set(me, u"SkeletalMeshComponent")) = Pick(40) ? &mesh : nullptr;
                    As<ScriptObject*>(set(me, u"SocketDataInstances")) = &holder;
                    As<ScriptObject*>(set(me, u"CollisionComponent")) = any(ways);
                    As<ScriptObject*>(set(me, u"PlayerPawn")) = Pick(5) ? player : nullptr;
                    As<ScriptObject*>(set(me, u"InterpAction")) = Pick(3) ? &film : nullptr;
                    As<ScriptObject*>(set(film, u"InterpData")) = any(datas);
                    for (const auto& one : SocketEffectsOf(m_to_guest.at(&holder)))
                        if (Pick(3))
                            As<ScriptName>(set(*m_machine.Use(one.what), u"DataName")) = m_machine.NameFrom(std::array{ u"Driving", u"Idling", u"Siren" }[Pick(3)]);
                    // Where it is
                    const float reach = Pick(3) ? 2500.0f : 400.0f;
                    const Native::Vector place{ at.x + some(-reach, reach), at.y + some(-reach, reach), at.z + some(-300, 100) };
                    As<Native::Vector>(set(me, u"Location")) = place;
                    As<Native::Matrix>(set(mesh, u"LocalToWorld")) = Native::Matrix::FromRotationAndOrigin({ int32_t(Pick(2000)), int32_t(Pick(65536)), 0 }, place);
                    if (Pick(3) == 0) // in front of it, or below
                    {
                        const Native::Members around = Native::Inside(m_machine, *m_machine.Use(As<ScriptObject*>(puts[2].value->data)), u"Bounds");
                        const Native::Vector centre = around.Get<Native::Vector>(u"Origin"), size = around.Get<Native::Vector>(u"BoxExtent");
                        As<Native::Vector>(set(*player, u"Location")) = { centre.x + some(-1, 1) * size.x, centre.y + some(-1, 1) * size.y, centre.z + some(-1, 1) * size.z };
                    }
                    // What it is made to do
                    As<uint8_t>(set(me, u"SearchLightState")) = uint8_t(Pick(12) ? Pick(4) : Pick(8));
                    As<float>(set(me, u"SearchLightStateTimer")) = Pick(2) ? some(0, 0.1f) : some(-1, 3);
                    As<float>(set(me, u"SideAngle")) = some(0, 90), As<float>(set(me, u"TargetFollowRate")) = some(0, 12), As<float>(set(me, u"MinPlayerDistance")) = some(0, 600);
                    As<float>(set(me, u"SearchConeRadius")) = some(500, 4000), As<float>(set(me, u"SearchConeAngle")) = some(5, 180), As<float>(set(me, u"InterpActionStopRate")) = some(0, 6);
                    As<float>(set(me, u"PlayerVisibilityThreshold")) = some(0, 60), As<float>(set(me, u"PlayerVisibilitySmoothRate")) = some(0, 15), As<float>(set(me, u"CurrentPlayerVisibility")) = some(0, 100);
                    As<float>(set(me, u"MatinePlayRate")) = Pick(3) ? some(0, 1) : some(0, 0.12f);
                    for (const char16_t* const flag : { u"InterpActionPlay", u"PlayerCollision", u"CarIsVisible" })
                        As<bool>(set(me, flag)) = Pick(2);
                    for (const char16_t* const way : { u"CurrentLightVector", u"DesiredLightVector" })
                        As<Native::Vector>(set(me, way)) = Pick(20) ? Native::Vector{ some(-1, 1), some(-1, 1), some(-1, 1) } : Native::Vector{};
                    for (const char16_t* const time : { u"SideSearchTime", u"LastSearchTime" })
                    {
                        const ObjectVariable& v = Native::VariableOf(m_machine, *me.type, time);
                        const Native::Members chance(m_machine, *v.structure, set(me, time));
                        for (const ObjectVariable& part : v.structure->variables)
                            if (part.type == VariableType::Float)
                                As<float>(chance.Data() + part.offset) = some(0, 4);
                            else if (part.type == VariableType::Bool)
                                As<bool>(chance.Data() + part.offset) = Pick(2);
                    }
                    // Its paint
                    if (const ScriptArray& materials = Native::Field<ScriptArray>(m_machine, mesh, u"Materials"); Pick(3))
                    {
                        ScriptArray& all = As<ScriptArray>(set(mesh, u"Materials"));
                        Native::ResizeArray(Native::ElementOf(m_machine, mesh, u"Materials"), all, std::max(materials.count, int32_t(1 + Pick(3))));
                        for (int32_t i = 0; i < all.count; i++)
                            if (Pick(3))
                                reinterpret_cast<ScriptObject**>(all.data)[i] = any(paints);
                        const int32_t which = int32_t(Pick(uint32_t(all.count)));
                        ScriptObject* const paint = reinterpret_cast<ScriptObject**>(all.data)[which];
                        ScriptObject* const parent = paint && m_program.IsA(m_machine.Use(paint)->type->id, m_program.Find(u"Engine.MaterialInstance")) ? Native::Field<ScriptObject*>(m_machine, *paint, u"Parent") : nullptr;
                        As<ScriptObject*>(set(me, u"CarMaterialBase")) = Pick(6) ? Pick(2) && parent ? parent : paint : any(paints);
                        if (Pick(3) && paint)
                        {
                            As<int32_t>(set(me, u"CarMaterialInstanceIdx")) = which;
                            As<ScriptName>(set(me, u"CarMaterialInstanceName")) = Pick(6) ? Native::Field<ScriptName>(m_machine, *paint, u"Name") : m_machine.NameFrom(u"None");
                        }
                        if (paint && Pick(2) && m_program.IsA(paint->type->id, m_program.Find(u"Engine.MaterialInstanceConstant")))
                        {
                            const ObjectVariable& list = Native::VariableOf(m_machine, *paint->type, u"ScalarParameterValues");
                            ScriptArray& numbers = As<ScriptArray>(set(*paint, u"ScalarParameterValues"));
                            Native::ResizeArray(*list.element, numbers, 1);
                            const Native::Members number(m_machine, *list.element->structure, numbers.data);
                            number.Get<ScriptName>(u"ParameterName") = m_machine.NameFrom(u"codeDissolveRatio"), number.Get<float>(u"ParameterValue") = Pick(2) ? 0.0f : Pick(3) ? some(0, 1) : 0.00005f;
                            faded++;
                        }
                    }
                    if (Pick(2)) // a script that waits for it
                    {
                        ScriptArray& all = As<ScriptArray>(set(me, u"GeneratedEvents"));
                        Native::ResizeArray(Native::ElementOf(m_machine, me, u"GeneratedEvents"), all, 1);
                        reinterpret_cast<ScriptObject**>(all.data)[0] = &event;
                        As<ScriptObject*>(set(event, u"ParentSequence")) = any(graphs), As<bool>(set(event, u"bEnabled")) = Pick(5), As<int32_t>(set(event, u"MaxTriggerCount")) = int32_t(Pick(3)), As<int32_t>(set(event, u"TriggerCount")) = int32_t(Pick(3));
                    }
                    std::vector<float> times(1 + Pick(4));
                    for (float& seconds : times)
                        seconds = Pick(6) ? some(0.005f, 0.1f) : some(0, 1.0f);
                    ScriptObject* const other = Pick(6) ? player : &me;
                    uint32_t state_before = 0;
                    const auto native = [&] {
                        PutNatively(puts);
                        state_before = Native::Field<uint8_t>(m_machine, me, u"SearchLightState");
                        const bool hit_before = Native::Field<bool>(m_machine, me, u"PlayerCollision");
                        switch (what)
                        {
                        case kTurns:
                            for (const float seconds : times)
                                Native::TickPoliceCar(m_machine, m_engine, me, seconds);
                            break;
                        case kMeets: Native::PoliceCarMeets(m_machine, m_engine, me, { other, nullptr, 0 }); break;
                        case kPrepares: Native::PreparePoliceCar(m_machine, m_engine, me); break;
                        case kInFilm: Native::PoliceCarInFilm(m_machine, me, film); break;
                        case kLeavesFilm: Native::PoliceCarLeftFilm(m_machine, me, &film); break;
                        }
                        locked += state_before != 2 && Native::Field<uint8_t>(m_machine, me, u"SearchLightState") == 2, struck += !hit_before && Native::Field<bool>(m_machine, me, u"PlayerCollision");
                    };
                    const auto original = [&]() -> uint32_t {
                        PutInOriginal(puts);
                        const uint32_t self = m_to_guest.at(&me);
                        for (const float seconds : times)
                        {
                            PPCContext& ctx = NewContext();
                            ctx.r3.u64 = self, ctx.f1.f64 = double(seconds);
                            if (what == kMeets)
                            {
                                const uint32_t side = Allocate(32);
                                std::memset(GuestMemory::Base() + side, 0, 32);
                                Write32(side, m_to_guest.at(other)), ctx.r5.u64 = side;
                            }
                            else if (what == kInFilm || what == kLeavesFilm)
                                ctx.r4.u64 = m_to_guest.at(&film);
                            constexpr uint32_t kSlots[] = { 456, 608, 908, 900, 904 };
                            if (const uint32_t code = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), Read32(Read32(self) + kSlots[what]))))
                                return code;
                            if (what != kTurns)
                                break;
                        }
                        return 0;
                    };
                    std::string why;
                    const int outcome = Both(title, "round " + std::to_string(round), me, round, why, native, original, nullptr);
                    good += outcome == 1, bad += outcome == 0, left += outcome < 0;
                    if (outcome < 0)
                        reasons[why]++;
                }
                if (m_list && what == kTurns)
                    std::printf("police cars: saw somebody %llu times, hit them %llu times, painted anew %llu times\n", static_cast<unsigned long long>(locked), static_cast<unsigned long long>(struck), static_cast<unsigned long long>(faded));
                Report(title, good, bad, left, reasons, functions, compared, untested, wrong, runs, abandoned, missing);
            }
        }
