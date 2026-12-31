// Part of ParityTest (script_test.cpp): which objects nobody needs any more, and what they do before they go.

        size_t m_unneeded = 0;
        std::unordered_set<const ScriptObject*> m_gone; // these are not compared

        // One thing of each kind that does something before it goes, whether somebody needs it or not
        void RunFarewells(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            std::vector<const ScriptObject*> all;
            for (const auto& [object, at] : m_to_guest)
                if (object->type && object->loaded && !m_world.IsClassDefault(*object))
                    all.push_back(object);
            std::sort(all.begin(), all.end(), [](const ScriptObject* a, const ScriptObject* b) { return a->path < b->path; });
            for (const char16_t* const cls : Native::WhoSaysGoodbye())
            {
                std::vector<ScriptObject*> some;
                if (const Native::DefinitionId id = m_program.Find(cls))
                    for (const ScriptObject* const one : all)
                        if (m_program.IsA(one->type->id, id))
                            some.push_back(const_cast<ScriptObject*>(one));
                if (some.empty())
                {
                    std::printf("nobody to say goodbye: %s\n", Plain(cls).c_str());
                    continue;
                }
                const std::string title = "goodbye of " + Plain(cls);
                uint32_t good = 0, bad = 0, left = 0;
                std::map<std::string, uint32_t> reasons;
                for (uint32_t round = g_from; round < g_from + std::min<uint32_t>(m_rounds, uint32_t(some.size()) * 2); round++)
                {
                    m_shown = bad >= 3 ? m_show : 0, g_running = title.c_str(), g_arena = kArena;
                    m_random.seed(round);
                    m_engine.memories = Memories();
                    ScriptObject& one = *some[some.size() <= m_rounds ? round % some.size() : Pick(uint32_t(some.size()))];
                    Native::EngineState& e = m_engine;
                    const auto keepers = [&] { return std::tie(e.entities, e.pickups, e.touched, e.impacts, e.blows, e.noises, e.foot_steps, e.thoughts, e.texts, e.streaming_areas, e.cameras); };
                    const auto before = [&] { return std::make_tuple(e.entities, e.pickups, e.touched, e.impacts, e.blows, e.noises, e.foot_steps, e.thoughts, e.texts, e.streaming_areas, e.cameras); }();
                    m_gone = { &one };
                    const auto native = [&] { Native::SayGoodbye(m_machine, m_engine, { &one }); };
                    const auto original = [&]() -> uint32_t {
                        PPCContext& ctx = NewContext();
                        const uint32_t guest = m_to_guest.at(&one);
                        ctx.r3.u64 = guest;
                        const uint32_t flags = Read32(guest + 8), others = Read32(guest + 12);
                        Write32(guest + 8, flags | 2), Write32(guest + 12, others | 0x8000); // nobody needs it, and it has begun to go: 8236A000 warns otherwise
                        uint32_t code = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), Read32(Read32(guest) + 28)));
                        if (!code && m_program.IsA(one.type->id, m_program.Find(u"GFxUI.GFxMoviePlayer"))) // a film ends when its memory is given back (8298F0F8), through this one
                        {
                            ctx.r3.u64 = guest;
                            code = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), Read32(Read32(guest) + 404)));
                        }
                        Write32(guest + 8, flags), Write32(guest + 12, others);
                        return code;
                    };
                    std::string why;
                    const int outcome = Both(title.c_str(), Plain(one.path), one, round, why, native, original, [](const Check&, const Differ&) {});
                    keepers() = before, m_gone.clear();
                    good += outcome == 1, bad += outcome == 0, left += outcome < 0;
                    if (outcome < 0)
                        reasons[why]++;
                }
                Report(title.c_str(), good, bad, left, reasons, functions, compared, untested, wrong, runs, abandoned, missing);
            }
        }

        void RunClearing(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            constexpr uint32_t kMark = 0x82377AE8, kClear = 0x823788C8, kFirst = 0x837A9184, kPool = 0x837A918C, kUnneeded = 2; // the bit in the first half of the flags
            for (const bool goes : { false, true })
            {
                const char* const kTitle = goes ? "what nobody needs goes" : "what nobody needs";
                ScriptObject* const info = Native::Steps::WorldInfo(m_engine);
                uint32_t good = 0, bad = 0, left = 0;
                for (const auto& [guest, native] : m_to_native) // how much of its data in the file is left after its variables: two lists of pairs
                    if (native->type && native->stored && m_program.IsA(native->type->id, m_program.Find(u"Engine.PrefabInstance")) && !m_world.IsClassDefault(*native))
                        native->engine_data = 8 + 8 * (Read32(guest + 480) + Read32(guest + 600));
                std::map<std::string, uint32_t> reasons;
                for (uint32_t round = g_from; round < g_from + m_rounds; round++)
                {
                    m_shown = bad >= 3 ? m_show : 0, g_running = kTitle, g_arena = kArena;
                    m_random.seed(round);
                    m_engine.memories = Memories();
                    std::vector<Put> puts;
                    std::vector<ScriptObject*> ours, theirs;
                    const auto put = [&](ScriptObject& o, const ObjectVariable& v) -> std::byte* {
                        for (const Put& one : puts)
                            if (one.object == &o && one.variable == &v)
                                return one.value->data;
                        puts.push_back({ &o, &v, std::make_unique<Block>(v) });
                        Native::CopyValue(v, puts.back().value->data, o.data + v.offset);
                        return puts.back().value->data;
                    };
                    for (uint32_t i = 0; round && i < 12; i++) // some have gone, and somebody forgets somebody
                    {
                        const std::vector<ScriptObject*>& actors = m_levels[Pick(uint32_t(m_levels.size()))].actors;
                        ScriptObject* const actor = actors.empty() ? nullptr : m_machine.Use(actors[Pick(uint32_t(actors.size()))]);
                        if (!actor || actor == info)
                            continue;
                        if (Pick(2))
                            As<bool>(put(*actor, Native::VariableOf(m_machine, *actor->type, u"bDeleteMe"))) = true;
                        ScriptObject* who = actor;
                        for (uint32_t steps = Pick(4); steps > 0; steps--) // someone near
                        {
                            std::vector<ScriptObject*> known;
                            for (const Native::ObjectType* t = who->type; t; t = t->parent)
                                for (const ObjectVariable& v : t->variables)
                                    if (v.type == VariableType::Object || v.type == VariableType::Component)
                                        if (ScriptObject* const o = *reinterpret_cast<ScriptObject**>(who->data + v.offset); o && o->loaded && o->type && m_to_guest.contains(o))
                                            known.push_back(o);
                            if (known.empty())
                                break;
                            who = known[Pick(uint32_t(known.size()))];
                        }
                        std::vector<const ObjectVariable*> links;
                        for (const Native::ObjectType* t = who->type; t; t = t->parent)
                            for (const ObjectVariable& v : t->variables)
                                if ((v.type == VariableType::Object || v.type == VariableType::Component) && t->parent) // not what it is itself
                                    links.push_back(&v);
                        if (!links.empty())
                        {
                            const ObjectVariable& v = *links[Pick(uint32_t(links.size()))];
                            std::memset(put(*who, v), 0, size_t(v.count) * v.element_size);
                        }
                    }
                    m_engine.hidden_levels = HiddenLevels(*info);
                    m_engine.always = [&](const ScriptObject& o) {
                        const auto it = m_to_guest.find(&o);
                        return it == m_to_guest.end() ? bool(o.stored) : Read32(it->second + 4) < Read32(kFirst) || (it->second >= Read32(kPool) && it->second < Read32(kPool + 4));
                    };
                    const auto native = [&] {
                        PutNatively(puts), ours = Native::FindUnneeded(m_machine, m_engine);
                        if (goes)
                            Native::SayGoodbye(m_machine, m_engine, ours);
                        std::erase_if(ours, [&](const ScriptObject* o) { return !m_to_guest.contains(o); });
                    };
                    const auto original = [&]() -> uint32_t {
                        PutInOriginal(puts);
                        PPCContext& ctx = NewContext();
                        const uint32_t found = Allocate(16);
                        if (goes) // the memory itself it gives back later, bit by bit
                            ctx.r3.u64 = 1ull << 58, ctx.r4.u64 = 0;
                        else
                            ctx.r3.u64 = found, ctx.r4.u64 = 1ull << 58;
                        const uint32_t code = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), goes ? kClear : kMark));
                        for (const auto& [object, at] : m_to_guest)
                            if (const uint32_t flags = Read32(at + 8); flags & kUnneeded)
                                Write32(at + 8, flags & ~kUnneeded), theirs.push_back(const_cast<ScriptObject*>(object));
                        if (goes)
                            m_gone.insert(theirs.begin(), theirs.end()), m_gone.insert(ours.begin(), ours.end());
                        return code;
                    };
                    Native::EngineState& e = m_engine;
                    const auto keepers = [&] { return std::tie(e.entities, e.pickups, e.touched, e.impacts, e.blows, e.noises, e.foot_steps, e.thoughts, e.texts, e.streaming_areas, e.cameras); };
                    const auto before = [&] { return std::make_tuple(e.entities, e.pickups, e.touched, e.impacts, e.blows, e.noises, e.foot_steps, e.thoughts, e.texts, e.streaming_areas, e.cameras); }();
                    std::string why;
                    const int outcome = Both(kTitle, "round " + std::to_string(round), *info, round, why, native, original, [&](const Check&, const Differ& differ) {
                        std::map<std::string, std::pair<std::vector<const ScriptObject*>, std::vector<const ScriptObject*>>> kinds;
                        const std::set<const ScriptObject*> a(theirs.begin(), theirs.end()), b(ours.begin(), ours.end());
                        // A mesh that is less detailed because it is far away, and a material as the graphics card gets it, know what they are drawn with. Natively that
                        // is the renderer's; such things are as they were when they are read again. And the original has made a list of kinds of games for itself.
                        const auto drawn_with = [&](const ScriptObject& o) {
                            for (const char16_t* const cls : { u"Engine.Texture", u"Engine.MaterialInterface", u"Engine.MaterialExpression" })
                                if (o.stored && m_program.IsA(o.type->id, m_program.Find(cls)))
                                    return true;
                            return m_program.IsA(o.type->id, m_program.Find(u"Engine.UIGameInfoSummary"));
                        };
                        const auto kind_of = [&](const ScriptObject* o) { return o->type ? Plain(m_program.Path(o->type->id)) : std::string("?"); };
                        for (const ScriptObject* const o : a)
                            if (o->type && !b.contains(o)) // not a package
                                kinds[kind_of(o)].first.push_back(o);
                        for (const ScriptObject* const o : b)
                            if (!a.contains(o) && !drawn_with(*o))
                                kinds[kind_of(o)].second.push_back(o);
                        m_unneeded += a.size();
                        for (const auto& [kind, both] : kinds)
                            for (int i = 0; i < 2; i++)
                                if (const auto& some = i ? both.second : both.first; !some.empty())
                                    differ(std::string(i ? "only natively " : "only the original ") + kind, std::to_string(some.size()), Plain(some[0]->path) + (some.size() > 1 ? ", " + Plain(some[1]->path) : ""));
                    });
                    keepers() = before;
                    m_gone.clear(), m_engine.hidden_levels.clear(), m_engine.always = nullptr;
                    good += outcome == 1, bad += outcome == 0, left += outcome < 0;
                    if (outcome < 0)
                        reasons[why]++;
                }
                std::printf("things that nobody needs: %zu\n", m_unneeded);
                Report(kTitle, good, bad, left, reasons, functions, compared, untested, wrong, runs, abandoned, missing);
            }
        }
