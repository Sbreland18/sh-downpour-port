// Part of ParityTest (script_test.cpp): what every object does right after it was loaded, function 6 of its class (PostLoad).

        void RunLoaded(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            constexpr uint32_t kFunction = 24, kNothing = 0x823697E8, kOfActors = 0x824A4F80, kOfSteps = 0x82BFE278, kOfComponents = 0x8244B1A0, kOfVolumes = 0x824A90A0, kOfLamps = 0x823FA3F8, kMost = 12; // of one class
            // What only a renderer or a mixer has a use for: the native game reads these files in other places
            static constexpr const char16_t* kElsewhere[] = { u"Engine.Surface", u"Engine.StaticMesh", u"Engine.SkeletalMesh", u"Engine.SoundNode", u"Engine.Font", u"Engine.PhysicsAsset", u"Engine.World", u"Engine.Level",
                u"Engine.Model", u"Engine.AnimSequence", u"Engine.AnimSet", u"Engine.FaceFXAsset", u"Engine.FaceFXAnimSet", u"GFxUI.GFxMovieInfo", u"Core.Field", u"Engine.MaterialExpression", u"Engine.AnimTree",
                u"Engine.ParticleModule", u"Engine.ParticleSystem", u"Engine.ParticleEmitter", u"Engine.ParticleLODLevel", u"Engine.ModelComponent", u"Engine.TerrainComponent", u"Engine.Texture",
                // These have their parts from their files, which only come once:
                u"Engine.StaticLightCollectionActor", u"Engine.StaticMeshCollectionActor",
                // No file of the game has one of these, or it only sees to what an editor shows of it:
                u"Engine.SceneCapture2DActor", u"Engine.SceneCaptureDepthActor", u"Engine.SceneCaptureCubeMapActor", u"Engine.SceneCapturePortalActor", u"Engine.PortalTeleporter", u"Engine.AnimNotify_ViewShake",
                u"Engine.SeqAct_StreamInTextures", u"Engine.LevelGridVolume", u"Engine.FluidInfluenceActor", u"Engine.FluidInfluenceComponent" };
            for (const auto& [at, o] : m_by_address)
                if (!m_engine.text_manager && o->type && m_program.IsA(o->type->id, m_program.Find(u"SHGame.LocalizationManager")) && !m_world.IsClassDefault(*o))
                    m_engine.text_manager = o;
            std::map<std::pair<uint32_t, std::string>, std::vector<std::pair<uint32_t, ScriptObject*>>> kinds;
            for (const auto& [at, o] : m_by_address)
            {
                if (!o->type || !m_to_guest.contains(o) || m_to_guest.at(o) != at)
                    continue;
                const uint32_t function = Read32(Read32(at) + kFunction);
                const auto is = [&](const char16_t* cls) { const Native::DefinitionId id = m_program.Find(cls); return id && m_program.IsA(o->type->id, id); };
                if (function == kNothing || std::any_of(std::begin(kElsewhere), std::end(kElsewhere), is))
                    continue;
                if ((function == kOfActors || function == kOfSteps || function == kOfComponents || function == kOfVolumes || function == kOfLamps) && m_world.IsClassDefault(*o))
                    continue; // hundreds of the same
                auto& all = kinds[{ function, Plain(m_program.Path(o->type->id)) }];
                if (all.size() < kMost)
                    all.push_back({ at, o });
            }
            uint32_t round = 0;
            for (const auto& [kind, all] : kinds)
            {
                const std::string title = "after loading " + kind.second;
                uint32_t good = 0, bad = 0, left = 0;
                std::map<std::string, uint32_t> reasons;
                // With many rounds each simple variable that a class has of its own or from its parents is changed in turn, too
                std::vector<const ObjectVariable*> simple;
                const auto can_change = [&](const ObjectVariable& v) {
                    using enum Native::VariableType;
                    return v.count == 1 && (v.type == Bool || v.type == Byte || v.type == Int || v.type == Float || v.type == Object || v.type == Component) &&
                           v.name != Native::ScriptName{ m_world.Names().Index(u"ObjectArchetype"), 0 } && // natively another place keeps it
                           v.name != Native::ScriptName{ m_world.Names().Index(u"bMorphingEnabled"), 0 }; // 8291ABE8 chooses the kind of a ground's shaders by it. The files hold only the kind that each ground was saved with, so
                                                                                                              // with the other the original finds none and drops its cached materials (8290D560); the native renderer keeps no such list
                };
                if (m_rounds > 40)
                    for (const Native::ObjectType* type = all[0].second->type; type->parent; type = type->parent)
                        for (const ObjectVariable& v : type->variables)
                            if (can_change(v))
                                simple.push_back(&v);
                const uint32_t usual = std::max(uint32_t(all.size()), std::min(m_rounds, 40u)), in_turn = uint32_t(simple.size());
                for (uint32_t i = 0; i < usual + in_turn; i++, round++)
                {
                    if (m_rounds > 40 && i % 8 != g_from % 8) // eight runs beside each other
                        continue;
                    const auto [at, o] = all[i % all.size()];
                    m_shown = bad ? m_show : 0;
                    g_arena = kArena;
                    g_running = title;
                    m_random.seed(round + g_from);
                    std::vector<Put> puts;
                    std::string told;
                    const auto change = [&](const ObjectVariable& v) {
                        puts.push_back({ o, &v, std::make_unique<Block>(v) });
                        std::byte* const to = puts.back().value->data;
                        Native::CopyValue(v, to, o->data + v.offset);
                        told += " " + Plain(m_world.Names().Text(v.name));
                        if (v.type == Native::VariableType::Bool)
                            As<bool>(to) = i < usual ? Pick(2) : !As<bool>(to);
                        else if (v.type == Native::VariableType::Byte)
                            As<uint8_t>(to) = uint8_t(Pick(4));
                        else if (v.type == Native::VariableType::Int)
                            As<int32_t>(to) = std::array{ 0, 1, 2, -1, 50, 101 }[Pick(6)];
                        else if (v.type == Native::VariableType::Float)
                            As<float>(to) = std::array{ 0.0f, 1.0f, -1.0f, 0.5f, 1000.0f }[Pick(5)];
                        else if (i >= usual || Pick(2))
                            As<ScriptObject*>(to) = nullptr;
                    };
                    for (uint32_t k = i < all.size() || i >= usual ? 0 : 1 + Pick(4); k--;) // as it is, then with some things changed. Those of its last classes more often
                    {
                        const Native::ObjectType* type = o->type;
                        for (uint32_t up = Pick(3); (up-- || type->variables.empty()) && type->parent;)
                            type = type->parent;
                        if (type->variables.empty())
                            continue;
                        const ObjectVariable& v = type->variables[Pick(uint32_t(type->variables.size()))];
                        if (can_change(v))
                            change(v);
                    }
                    if (i >= usual)
                        change(*simple[(i - usual) % simple.size()]);
                    std::string why;
                    const int outcome = Both(title, Plain(o->path) + told, *o, round, why, [&] {
                        PutNatively(puts), Native::AfterLoading(m_machine, *o, &m_engine);
                        Native::Inside(m_machine, *o, u"ObjectFlags").Get<int32_t>(u"B") |= 8; // it was done: only the original keeps that
                        if (Native::Steps::Is(m_machine, *o, u"Engine.Terrain")) // whose pictures the renderer makes again
                            if (const ScriptArray& pictures = Native::Field<ScriptArray>(m_machine, *o, u"WeightedTextureMaps"); true)
                                for (int32_t k = 0; k < pictures.count; k++)
                                    if (ScriptObject* const picture = m_machine.Use(reinterpret_cast<ScriptObject**>(pictures.data)[k]))
                                        Native::Inside(m_machine, *picture, u"Resource").Get<int32_t>(u"Dummy") = 0;
                    }, [&]() -> uint32_t {
                        PutInOriginal(puts);
                        PPCContext& ctx = NewContext();
                        ctx.r3.u64 = at;
                        return RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), kind.first));
                    }, nullptr);
                    good += outcome == 1, bad += outcome == 0, left += outcome < 0;
                    if (outcome < 0)
                        reasons[why]++;
                }
                Report(title.c_str(), good, bad, left, reasons, functions, compared, untested, wrong, runs, abandoned, missing);
            }
        }
