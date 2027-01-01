// Part of ParityTest (script_test.cpp): things that run into each other, and what each of them does about it.

        // Reports as the physics library would make them, of all kinds of actors, with the turns of the manager of what is heard of them in between.
        void RunMeetings(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            const auto live = [&](const char16_t* cls) { return m_live[m_program.Find(cls)]; };
            const std::vector<ScriptObject*> actors = live(u"Engine.Actor"), effects = live(u"Engine.ParticleSystemComponent"), sounds = live(u"Engine.AudioComponent"), matters = live(u"Engine.PhysicalMaterial");
            const std::vector<ScriptObject*> weapons = live(u"SHGame.SHInventory_Weapon"), pawns = live(u"SHGame.SHPawn"), graphs = live(u"Engine.Sequence"), numbers = live(u"Engine.SeqVar_Float"), places = live(u"Engine.SeqVar_Vector");
            std::vector<ScriptObject*> bodies, meshes, movable; // parts of actors with a body, those made of a mesh, and those whose body can move
            for (ScriptObject* const c : live(u"Engine.PrimitiveComponent"))
                if (Native::Field<ScriptObject*>(m_machine, *c, u"Owner"))
                {
                    if (Native::FirstBody(m_machine, *c))
                    {
                        bodies.push_back(c);
                        if (m_bodies.at(Native::FirstBody(m_machine, *c)).moves)
                            movable.push_back(c);
                    }
                    if (m_program.IsA(c->type->id, m_program.Find(u"Engine.StaticMeshComponent")))
                        meshes.push_back(c);
                }
            const auto usual = [&](const char16_t* cls) { return m_machine.Use(m_machine.DefaultObject(Native::Persons::ClassObject(m_machine, m_program.Find(cls)))); };
            ScriptObject* const event = usual(u"Engine.SeqEvent_RigidBodyCollision");
            ScriptObject* const manager = m_engine.impacts;
            if (bodies.empty() || actors.empty() || effects.empty() || sounds.empty() || matters.empty() || !manager || !m_engine.solid)
                return;
            struct Turn // reports, or if there are none, time that passes
            {
                std::vector<Native::Meeting> meetings;
                std::vector<Native::Shove> shoves;
                float seconds = 0.0f;
            };
            constexpr uint32_t kSecondSound = 0x83745620; // -31884:22048
            enum Kind { kActor, kThing, kPushed, kPerson, kPiece, kPickup, kMissile, kKinds };
            constexpr std::array kNames{ "meetings of actors", "meetings of things that fall", "meetings of what is pushed", "meetings of persons", "meetings of pieces", "meetings of pickups", "meetings of missiles" };
            std::array<uint32_t, kKinds> good{}, bad{}, left{};
            std::array<std::map<std::string, uint32_t>, kKinds> reasons;
            uint64_t pushed = 0;
            for (uint32_t round = g_from; round < g_from + m_rounds; round++)
                for (uint32_t kind = 0; kind < kKinds; kind++)
                {
                    m_shown = bad[kind] >= 3 ? m_show : 0, g_running = "meetings", g_arena = kArena;
                    m_random.seed(round * kKinds + kind);
                    m_engine.memories = Memories();
                    std::vector<Put> puts;
                    const auto set = [&](ScriptObject& o, const char16_t* name) -> std::byte* {
                        const ObjectVariable& v = Native::VariableOf(m_machine, *o.type, name);
                        for (const Put& one : puts)
                            if (one.object == &o && one.variable == &v)
                                return one.value->data;
                        puts.push_back({ &o, &v, std::make_unique<Block>(v) });
                        Native::CopyValue(v, puts.back().value->data, o.data + v.offset);
                        return puts.back().value->data;
                    };
                    const auto some = [&](float low, float high) { return low + (high - low) * float(Pick(10001)) * 1e-4f; };
                    const auto any = [&](const std::vector<ScriptObject*>& all) { return all.empty() ? nullptr : m_machine.Use(all[Pick(uint32_t(all.size()))]); };
                    const auto way = [&](float most) { return Native::Vector{ some(-most, most), some(-most, most), some(-most, most) }; };
                    const auto unit = [&] {
                        if (Pick(3) == 0)
                            return std::array{ Native::Vector{ 0, 0, 1 }, Native::Vector{ 1, 0, 0 }, Native::Vector{ 0, -1, 0 } }[Pick(3)];
                        const Native::Vector v = way(1);
                        const float by = 1.0f / std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z + 1e-6f);
                        return Native::Vector{ v.x * by, v.y * by, v.z * by };
                    };
                    ScriptObject* self = nullptr;
                    switch (kind)
                    {
                    case kActor: self = any(actors); break;
                    case kThing: self = usual(std::array{ u"Engine.KActor", u"Engine.KActorSpawnable", u"Engine.KActorFromStatic", u"GameFramework.GameKActorSpawnableEffect" }[Pick(4)]); break;
                    case kPushed: self = usual(u"SHGame.PushableObject"); break;
                    case kPerson: self = any(pawns); break;
                    case kPiece: self = usual(u"SHGame.SHSimplePhysObject"); break;
                    default: self = Pick(2) ? any(live(u"SHGame.SHPickup")) : nullptr; self = self ? self : usual(u"SHGame.SHPickup"); break;
                    }
                    if (!self)
                        continue;
                    ScriptObject& me = *m_machine.Use(self);
                    const auto body_of = [&](ScriptObject& c) { return Native::FirstBody(m_machine, c); };
                    const auto side_of = [&](ScriptObject* actor, ScriptObject* component) {
                        Native::SolidSide side{ actor, component, int32_t(Pick(3)) };
                        if (ScriptObject* const body = component ? body_of(*component) : nullptr)
                        {
                            side.body = Native::Field<int32_t>(m_machine, *body, u"BodyIndex");
                            As<Native::Vector>(set(*body, u"PreviousVelocity")) = Pick(3) ? way(Pick(2) ? 400.0f : 40.0f) : Native::Vector{};
                        }
                        return side;
                    };
                    const Native::Vector here = Native::Field<Native::Vector>(m_machine, me, u"Location");
                    if (kind != kActor && kind != kPerson && me.path.find(u"Default__") != std::u16string::npos)
                        As<Native::Vector>(set(me, u"Location")) = way(1000), As<Native::Rotator>(set(me, u"Rotation")) = { int32_t(Pick(65536)), int32_t(Pick(65536)), int32_t(Pick(65536)) }, As<float>(set(me, u"DrawScale")) = Pick(2) ? 1.0f : some(0.5f, 2);
                    if (Pick(20) == 0)
                        As<bool>(set(me, u"bDeleteMe")) = true;
                    if (kind == kActor && Pick(4))
                    {
                        ScriptArray& events = As<ScriptArray>(set(me, u"GeneratedEvents"));
                        const ObjectVariable& element = Native::ElementOf(m_machine, me, u"GeneratedEvents");
                        Native::InsertInArray(element, events, events.count, 1);
                        As<ScriptObject*>(events.data + size_t(events.count - 1) * element.element_size) = event;
                        As<bool>(set(*event, u"bEnabled")) = Pick(10) != 0, As<bool>(set(*event, u"bPlayerOnly")) = Pick(5) == 0, As<int32_t>(set(*event, u"MaxTriggerCount")) = int32_t(Pick(3));
                        As<float>(set(*event, u"MinCollisionVelocity")) = some(0, 300), As<float>(set(*event, u"ReTriggerDelay")) = Pick(2) ? 0.0f : 0.5f;
                        As<ScriptObject*>(set(*event, u"ParentSequence")) = any(graphs);
                        ScriptArray& links = As<ScriptArray>(set(*event, u"VariableLinks"));
                        const ObjectVariable& link = Native::ElementOf(m_machine, *event, u"VariableLinks");
                        Native::ResizeArray(link, links, 2);
                        for (int32_t i = 0; i < 2; i++)
                        {
                            const Native::Members one(m_machine, *link.structure, links.data + size_t(i) * link.element_size);
                            one.Get<std::u16string>(u"LinkDesc") = i ? u"ImpactLocation" : +u"ImpactVelocity";
                            one.Get<ScriptObject*>(u"ExpectedType") = Native::Persons::ClassObject(m_machine, m_program.Find(i ? u"Engine.SeqVar_Vector" : u"Engine.SeqVar_Float"));
                            ScriptArray& to = one.Get<ScriptArray>(u"LinkedVariables");
                            const auto& all = i ? places : numbers;
                            Native::ResizeArray(one.ElementOf(u"LinkedVariables"), to, all.empty() ? 0 : int32_t(Pick(3)));
                            for (int32_t k = 0; k < to.count; k++)
                                reinterpret_cast<ScriptObject**>(to.data)[k] = any(all);
                        }
                    }
                    const float now = Native::Field<float>(m_machine, *Native::Steps::WorldInfo(m_engine), u"TimeSeconds");
                    if (kind == kThing)
                    {
                        As<ScriptObject*>(set(me, u"ImpactEffectComponent")) = Pick(5) ? any(effects) : nullptr, As<ScriptObject*>(set(me, u"SlideEffectComponent")) = Pick(5) ? any(effects) : nullptr;
                        for (const char16_t* name : { u"ImpactSoundComponent", u"ImpactSoundComponent2", u"SlideSoundComponent" })
                            As<ScriptObject*>(set(me, name)) = Pick(6) ? any(sounds) : nullptr;
                        As<bool>(set(me, u"bSlideActive")) = Pick(3) == 0, As<bool>(set(me, u"bCurrentSlide")) = Pick(2);
                        As<float>(set(me, u"LastImpactTime")) = now - some(0, 1), As<float>(set(me, u"LastSlideTime")) = now - some(0, 1);
                        for (const char16_t* name : { u"ImpactEffectInfo", u"SlideEffectInfo" })
                        {
                            const Native::Members info(m_machine, *Native::VariableOf(m_machine, *me.type, name).structure, set(me, name));
                            info.Get<float>(u"Threshold") = some(0, 200), info.Get<float>(u"ReFireDelay") = some(0, 0.6f);
                        }
                    }
                    if (kind == kPickup || kind == kMissile)
                    {
                        As<uint8_t>(set(me, u"m_State")) = kind == kMissile ? 2 : uint8_t(Pick(2) * 3);
                        ScriptObject* const thing = any(weapons);
                        if (ScriptObject*& item = As<ScriptObject*>(set(me, u"m_Item")); thing && (!item || Pick(2)))
                            item = thing;
                        ScriptObject* const item = As<ScriptObject*>(set(me, u"m_Item"));
                        As<ScriptObject*>(set(me, u"m_Creater")) = any(pawns);
                        As<Native::Vector>(set(me, u"Velocity")) = way(600), As<Native::Vector>(set(me, u"AngularVelocity")) = way(6);
                        if (ScriptObject*& shape = As<ScriptObject*>(set(me, u"CollisionComponent")); item && (!shape || Pick(3) == 0))
                            shape = Native::Field<ScriptObject*>(m_machine, *m_machine.Use(item), u"m_Mesh");
                        if (item && m_program.IsA(item->type->id, m_program.Find(u"SHGame.SHInventory_Weapon")))
                            As<float>(set(*item, u"m_Durability")) = Pick(4) ? some(10, 100) : 0.5f, As<int32_t>(set(*item, u"m_Flags")) = int32_t(Pick(32));
                    }
                    std::vector<Turn> turns(1 + Pick(4));
                    std::vector<ScriptObject*> loose; // parts that may move freely now
                    m_led.clear();
                    if (kind == kPushed)
                        m_led[&me] = 1e-5f; // the two libraries keep how fast a body is in metres, one of them after it was in the game's units
                    for (Turn& turn : turns)
                    {
                        if (&turn != &turns.front() && Pick(2))
                        {
                            turn.seconds = Pick(5) ? some(0.005f, 0.1f) : some(0, 11);
                            continue;
                        }
                        const auto touches_near = [&](ScriptObject* c) {
                            std::vector<Native::SolidTouch> touches(Pick(12) ? 1 + Pick(4) : 0);
                            const auto bounds = c ? Native::Field<Native::MeshBounds>(m_machine, *c, u"Bounds") : Native::MeshBounds{ { here, { 50, 50, 50 } }, 50 };
                            const Native::Vector n = unit();
                            const float fast = Pick(2) ? 500.0f : 60.0f;
                            for (Native::SolidTouch& one : touches)
                            {
                                const Native::Vector &e = bounds.box.extent, &m = bounds.box.centre;
                                one.place = { m.x + some(-1, 1) * e.x, m.y + some(-1, 1) * e.y, m.z + some(-1, 1) * e.z };
                                one.normal = Pick(4) ? n : unit(), one.depth = some(-2, 25), one.speed = { way(fast), way(fast) };
                                if (Pick(8) == 0)
                                    one.speed[1] = {};
                                one.matter = { any(matters), Pick(8) ? any(matters) : nullptr };
                            }
                            return touches;
                        };
                        for (uint32_t i = 1 + Pick(3); i--;)
                        {
                            Native::Meeting one;
                            ScriptObject *const with = Pick(5) ? any(Pick(2) && !meshes.empty() ? meshes : bodies) : nullptr, *const own = Pick(8) ? any(bodies) : nullptr;
                            ScriptObject* whom = with ? Native::Field<ScriptObject*>(m_machine, *with, u"Owner") : nullptr;
                            if (kind == kMissile && Pick(4) == 0 && !pawns.empty())
                                whom = any(pawns);
                            Native::SolidSide mine = side_of(&me, own), theirs = side_of(whom, with);
                            const bool second = Pick(2);
                            one.sides = second ? std::array{ theirs, mine } : std::array{ mine, theirs };
                            one.hears[second] = Pick(12) != 0, one.hears[!second] = kind == kActor && Pick(4) == 0;
                            one.touches = touches_near(with);
                            turn.meetings.push_back(std::move(one));
                        }
                        if (kind == kPerson)
                            for (uint32_t i = Pick(3); i--;)
                            {
                                ScriptObject* const what = any(Pick(4) && !movable.empty() ? movable : bodies);
                                if (Pick(2))
                                    As<Native::Vector>(set(me, u"Velocity")) = Pick(6) ? way(250) : Native::Vector{};
                                As<float>(set(me, u"RBPushStrength")) = some(1, 100);
                                if (Pick(4))
                                    loose.push_back(what);
                                Native::Shove one{ &me, side_of(Native::Field<ScriptObject*>(m_machine, *what, u"Owner"), what), touches_near(what) };
                                for (Native::SolidTouch& touch : one.touches)
                                    if (Pick(4))
                                        touch.place = here + way(80);
                                turn.shoves.push_back(std::move(one));
                            }
                    }
                    const bool second_sound = Pick(2);
                    const auto native = [&] {
                        PutNatively(puts);
                        for (ScriptObject* const c : loose)
                            Native::HoldBody(m_machine, m_engine, *c, false);
                        m_engine.second_impact_sound = second_sound;
                        for (const Turn& turn : turns)
                            if (turn.meetings.empty())
                                Native::TickFalls(m_machine, m_engine, *manager, turn.seconds);
                            else
                                Native::TellOfMeetings(m_machine, m_engine, turn.meetings, turn.shoves);
                    };
                    const auto original = [&]() -> uint32_t {
                        PutInOriginal(puts);
                        Write32(kSecondSound, second_sound);
                        for (ScriptObject* const c : loose)
                        {
                            PPCContext& ctx = NewContext();
                            ctx.r3.u64 = m_to_guest.at(c), ctx.r4.u64 = 0;
                            if (const uint32_t code = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), Read32(Read32(m_to_guest.at(c)) + 328))))
                                return code;
                        }
                        g_shoves.clear();
                        const auto real = [](uint32_t at, float v) { Write32(at, std::bit_cast<uint32_t>(v)); };
                        const auto place = [&](uint32_t at, const Native::Vector& v) { real(at, v.x), real(at + 4, v.y), real(at + 8, v.z); };
                        const auto object = [&](uint32_t at, const ScriptObject* o) { Write32(at, o ? m_to_guest.at(o) : 0); };
                        const auto side = [&](uint32_t at, const Native::SolidSide& s) { object(at, s.actor), object(at + 4, s.component), Write32(at + 8, uint32_t(s.body)); };
                        const auto list = [&](uint32_t at, uint32_t count, uint32_t size) {
                            const uint32_t data = count ? Allocate(count * size) : 0;
                            Write32(at, data), Write32(at + 4, count), Write32(at + 8, count);
                            return data;
                        };
                        const auto touches = [&](uint32_t to, const std::vector<Native::SolidTouch>& all) {
                            uint32_t at = list(to, uint32_t(all.size()), 60);
                            for (const Native::SolidTouch& one : all)
                            {
                                place(at, one.place), place(at + 12, one.normal), real(at + 24, one.depth), place(at + 28, one.speed[0]), place(at + 40, one.speed[1]);
                                object(at + 52, one.matter[0]), object(at + 56, one.matter[1]), at += 60;
                            }
                        };
                        for (const Turn& turn : turns)
                        {
                            PPCContext& ctx = NewContext();
                            uint32_t function = 0x82B94DD8;
                            if (turn.meetings.empty())
                                ctx.r3.u64 = m_to_guest.at(manager), ctx.f1.f64 = double(turn.seconds);
                            else
                            {
                                const uint32_t scene = Allocate(256);
                                uint32_t at = list(scene + 72, uint32_t(turn.meetings.size()), 68);
                                for (const Native::Meeting& one : turn.meetings)
                                {
                                    Write32(at, one.hears[0]), Write32(at + 4, one.hears[1]), side(at + 8, one.sides[0]), side(at + 20, one.sides[1]), touches(at + 32, one.touches);
                                    place(at + 44, { 12345, 12345, 12345 }), place(at + 56, { 12345, 12345, 12345 }); // the forces, which nobody asks for
                                    at += 68;
                                }
                                at = list(scene + 84, uint32_t(turn.shoves.size()), 28);
                                for (const Native::Shove& one : turn.shoves)
                                    object(at, one.person), side(at + 4, one.what), touches(at + 16, one.touches), at += 28;
                                ctx.r3.u64 = scene, function = 0x827A7E38;
                            }
                            if (const uint32_t code = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), function)))
                                return code;
                        }
                        return 0;
                    };
                    std::string why;
                    const int outcome = Both(kNames[kind], "round " + std::to_string(round) + ", " + std::to_string(turns.size()) + " turns", me, round, why, native, original, [&](const Check&, const Differ& differ) {
                        if ((Read32(kSecondSound) != 0) != m_engine.second_impact_sound)
                            differ("whose turn it is of two sounds", std::to_string(Read32(kSecondSound)), std::to_string(m_engine.second_impact_sound));
                        for (const auto& [instance, id] : m_engine.solid->of)
                        {
                            if (!m_to_guest.contains(instance))
                                continue;
                            const uint32_t body = Read32(m_to_guest.at(instance) + 96);
                            const Native::SolidWorld& world = m_engine.solid->world;
                            Native::Vector force{}, turn{};
                            for (const auto& [on, f, at] : g_shoves)
                                if (on == body && world.IsFree(id))
                                {
                                    const Native::Vector c = world.CentreOf(id), r{ at.x - c.x * 0.02f, at.y - c.y * 0.02f, at.z - c.z * 0.02f };
                                    force = force + f, turn = turn + Native::Vector{ r.y * f.z - r.z * f.y, r.z * f.x - r.x * f.z, r.x * f.y - r.y * f.x };
                                    pushed++;
                                }
                            const auto [ours, turns_ours] = world.ForcesOn(id);
                            const auto size = [](const Native::Vector& v) { return std::fabs(v.x) + std::fabs(v.y) + std::fabs(v.z); };
                            const auto apart = [&](const Native::Vector& a, const Native::Vector& b) { return size({ a.x - b.x, a.y - b.y, a.z - b.z }); };
                            // Added up in another order; and how far a force is from the centre of a body is only known as exactly as places are
                            if (apart(force, ours) > 1e-5f * size(force) || apart(turn, turns_ours) > 1e-5f * size(turn) + 1e-3f * size(force))
                                differ(Plain(instance->path) + " is pushed", std::format("{} {} {}, {} {} {}", force.x, force.y, force.z, turn.x, turn.y, turn.z), std::format("{} {} {}, {} {} {}", ours.x, ours.y, ours.z, turns_ours.x, turns_ours.y, turns_ours.z));
                        }
                    });
                    m_led.clear();
                    good[kind] += outcome == 1, bad[kind] += outcome == 0, left[kind] += outcome < 0;
                    if (outcome < 0)
                        reasons[kind][why]++;
                }
            if (m_list)
                std::printf("meetings: %zu parts with bodies, %zu that can move, %llu pushes\n", bodies.size(), movable.size(), static_cast<unsigned long long>(pushed));
            for (uint32_t kind = 0; kind < kKinds; kind++)
                Report(kNames[kind], good[kind], bad[kind], left[kind], reasons[kind], functions, compared, untested, wrong, runs, abandoned, missing);
        }
