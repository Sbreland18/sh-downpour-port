// Part of ParityTest (script_test.cpp): the pictures that are laid over what the player sees, as time passes.

        void RunScreenPictures(uint32_t& functions, uint32_t& compared, uint32_t& untested, uint32_t& wrong, uint64_t& runs, uint64_t& abandoned, std::map<std::string, uint32_t>& missing)
        {
            constexpr const char* kTitle = "pictures over the screen";
            ScriptObject* const pictures = Native::PicturesOnScreen(m_machine, m_engine);
            ScriptObject* const info = Native::Steps::WorldInfo(m_engine);
            if (!pictures || !info)
                return;
            std::vector<ScriptObject*> chains, materials, cameras;
            for (const auto& [object, at] : m_to_guest)
                if (object->type && !m_world.IsClassDefault(*object))
                    for (const auto& [list, cls] : { std::pair{ &chains, u"Engine.PostProcessChain" }, { &materials, u"Engine.MaterialEffect" }, { &cameras, u"Engine.CameraActor" } })
                        if (m_program.IsA(object->type->id, m_program.Find(cls)))
                            list->push_back(const_cast<ScriptObject*>(object));
            for (auto* const list : { &chains, &materials, &cameras })
                std::sort(list->begin(), list->end(), [](const ScriptObject* a, const ScriptObject* b) { return a->path < b->path; });
            std::erase(chains, Native::Field<ScriptObject*>(m_machine, *pictures, u"GlobalPostProcessChain"));
            std::printf("%zu chains, %zu effects with materials, %zu cameras\n", chains.size(), materials.size(), cameras.size());
            uint32_t good = 0, bad = 0, left = 0;
            std::map<std::string, uint32_t> reasons;
            for (uint32_t round = g_from; round < g_from + m_rounds; round++)
            {
                m_shown = bad >= 3 ? m_show : 0, g_running = kTitle, g_arena = kArena;
                m_random.seed(round);
                m_engine.memories = Memories();
                std::vector<Put> puts;
                const auto put = [&](ScriptObject& o, const char16_t* name) -> std::byte* {
                    const ObjectVariable& v = Native::VariableOf(m_machine, *m_machine.Use(&o)->type, name);
                    puts.push_back({ &o, &v, std::make_unique<Block>(v) });
                    Native::CopyValue(v, puts.back().value->data, o.data + v.offset);
                    return puts.back().value->data;
                };
                const auto list = [&](const char16_t* name, int32_t count, const auto& fill) {
                    const ObjectVariable& v = Native::VariableOf(m_machine, *pictures->type, name);
                    ScriptArray& all = As<ScriptArray>(put(*pictures, name));
                    Native::ResizeArray(*v.element, all, 0), Native::ResizeArray(*v.element, all, count);
                    for (int32_t i = 0; i < count; i++)
                        fill(Native::Members(m_machine, *v.element->structure, all.data + size_t(i) * v.element->element_size));
                };
                const auto number = [&] { return float(int32_t(Pick(200)) - 20) * 0.03125f; };
                // Every number, byte and yes or no of a structure; what a structure in it has too
                const std::function<void(const Native::Members&)> anything = [&](const Native::Members& of) {
                    for (const ObjectVariable& v : of.Type().variables)
                    {
                        std::byte* const at = of.Data() + v.offset;
                        if (v.type == Native::VariableType::Float)
                            As<float>(at) = number();
                        else if (v.type == Native::VariableType::Byte)
                            As<uint8_t>(at) = uint8_t(Pick(4) ? Pick(256) : Pick(4));
                        else if (v.type == Native::VariableType::Bool)
                            As<bool>(at) = Pick(2) != 0;
                        else if (v.type == Native::VariableType::Structure)
                            anything(Native::Members(m_machine, *v.structure, at));
                    }
                };
                const auto structure = [&](ScriptObject& o, const char16_t* name) { return Native::Members(m_machine, *Native::VariableOf(m_machine, *o.type, name).structure, put(o, name)); };
                const float now = Pick(12) ? 100.0f : 0.0f;
                As<float>(put(*info, u"TimeSeconds")) = As<float>(put(*info, u"RealTimeSeconds")) = now;
                As<bool>(put(*pictures, u"bPostProcessChanged")) = Pick(3) == 0;
                As<uint8_t>(put(*pictures, u"PprType")) = uint8_t(Pick(3));
                As<float>(put(*pictures, u"MaximumStereoscopy")) = number();
                const uint8_t kind = As<uint8_t>(puts[puts.size() - 2].value->data);
                if (!As<bool>(puts[puts.size() - 3].value->data)) // the chain that is there has the effect that belongs to it
                    As<uint8_t>(puts[puts.size() - 2].value->data) = kind ? Native::Field<uint8_t>(m_machine, *pictures, u"PprType") : kind;
                for (const char16_t* const name : { u"LastUberPostProcessSettings", u"CurrentUberPostProcessSettings", u"DesiredUberPostProcessSettings" })
                {
                    const Native::Members one = structure(*pictures, name);
                    anything(one);
                    one.Get<float>(u"BlendTime") = std::array{ 0.0f, 1.0f, 2.5f }[Pick(3)];
                }
                As<float>(put(*pictures, u"UberPostProcessSettingsBlendStarTime")) = now - std::array{ 0.0f, 0.3f, 0.999f, 1.0f, 2.0f, 4.0f }[Pick(6)];
                if (Pick(2) && !chains.empty())
                    list(u"DesiredState", int32_t(Pick(4)), [&](const Native::Members& one) {
                        one.Get<ScriptObject*>(u"ProcessChain") = chains[Pick(uint32_t(chains.size()))], one.Get<float>(u"BlendTime") = number(), one.Get<bool>(u"EffectsDuplicationRequested") = Pick(4) == 0;
                    });
                if (!materials.empty())
                    list(u"MaterialInstances", int32_t(Pick(4)), [&](const Native::Members& one) {
                        ScriptObject* const effect = materials[Pick(uint32_t(materials.size()))];
                        ScriptObject* const material = m_machine.Use(Native::Field<ScriptObject*>(m_machine, *m_machine.Use(effect), u"Material"));
                        one.Get<ScriptObject*>(u"Effect") = effect;
                        one.Get<ScriptObject*>(u"Instance") = material && m_program.IsA(material->type->id, m_program.Find(u"Engine.MaterialInstanceConstant")) && Pick(4) ? material : nullptr;
                        one.Get<ScriptName>(u"ParameterName") = Native::Field<ScriptName>(m_machine, *effect, u"BlendParameterName");
                        one.Get<float>(u"BlendStartTime") = now - std::array{ 0.0f, 0.3f, 1.0f, 3.0f }[Pick(4)], one.Get<float>(u"BlendDuration") = std::array{ 0.0f, 1.0f, 2.0f }[Pick(3)];
                        one.Get<uint8_t>(u"BlendState") = uint8_t(Pick(3));
                    });
                if (ScriptObject* const player = Native::FirstPlayer(m_machine, m_engine); player && !cameras.empty() && Pick(3) == 0)
                    if (ScriptObject* const camera = Native::Field<ScriptObject*>(m_machine, *player, u"PlayerCamera"))
                    {
                        ScriptObject& seen = *m_machine.Use(cameras[Pick(uint32_t(cameras.size()))]);
                        structure(*m_machine.Use(camera), u"ViewTarget").Get<ScriptObject*>(u"Target") = &seen;
                        As<float>(put(seen, u"CamOverridePostProcessAlpha")) = Pick(3) ? 0.5f : 0.0f, anything(structure(seen, u"CamOverridePostProcess"));
                    }
                const auto native = [&] { PutNatively(puts), Native::TickScreenPictures(m_machine, m_engine, *pictures), m_machine.ClearWarnings(); };
                const auto original = [&]() -> uint32_t {
                    PutInOriginal(puts), FilesForOriginal();
                    PPCContext& ctx = NewContext();
                    const uint32_t guest = ctx.r3.u32 = m_to_guest.at(pictures);
                    ctx.r3.u64 = guest;
                    const uint32_t code = RunOriginal(ctx, PPC_LOOKUP_FUNC(GuestMemory::Base(), Read32(Read32(guest) + 312)));
                    g_warnings = 0;
                    return code;
                };
                std::string why;
                const int outcome = Both(kTitle, "round " + std::to_string(round), *pictures, round, why, native, original, [](const Check&, const Differ&) {});
                good += outcome == 1, bad += outcome == 0, left += outcome < 0;
                if (outcome < 0)
                    reasons[why]++;
            }
            Report(kTitle, good, bad, left, reasons, functions, compared, untested, wrong, runs, abandoned, missing);
        }
